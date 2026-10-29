#include "core/Client.hpp"
#include "utils/Runtime.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <malloc.h>
#endif

thread_local bool countAllocations = false;
thread_local std::size_t allocations = 0;

void *operator new(
    std::size_t size
) {
    if (countAllocations)
        ++allocations;
    if (auto *memory = std::malloc(size ? size : 1))
        return memory;
    throw std::bad_alloc();
}
void *operator new[](
    std::size_t size
) {
    return ::operator new(size);
}
void operator delete(
    void *memory
) noexcept {
    std::free(memory);
}
void operator delete[](
    void *memory
) noexcept {
    std::free(memory);
}
void operator delete(
    void *memory,
    std::size_t
) noexcept {
    std::free(memory);
}
void operator delete[](
    void *memory,
    std::size_t
) noexcept {
    std::free(memory);
}
void *operator new(
    std::size_t size,
    std::align_val_t alignment
) {
    if (countAllocations)
        ++allocations;
    auto value = static_cast<std::size_t>(alignment);
#ifdef _WIN32
    auto *memory = _aligned_malloc(size ? size : 1, value);
#else
    void *memory = nullptr;
    if (posix_memalign(&memory, value, size ? size : 1))
        memory = nullptr;
#endif
    if (memory)
        return memory;
    throw std::bad_alloc();
}
void *operator new[](
    std::size_t size,
    std::align_val_t alignment
) {
    return ::operator new(size, alignment);
}
void operator delete(
    void *memory,
    std::align_val_t
) noexcept {
#ifdef _WIN32
    _aligned_free(memory);
#else
    std::free(memory);
#endif
}
void operator delete[](
    void *memory,
    std::align_val_t alignment
) noexcept {
    ::operator delete(memory, alignment);
}
void operator delete(
    void *memory,
    std::size_t,
    std::align_val_t alignment
) noexcept {
    ::operator delete(memory, alignment);
}
void operator delete[](
    void *memory,
    std::size_t,
    std::align_val_t alignment
) noexcept {
    ::operator delete(memory, alignment);
}

void checkRing() {
    constexpr std::size_t capacity = 128;
    constexpr auto maximum = capacity - sizeof(MessageHeader);
    for (auto invalid : {std::size_t{0}, std::size_t{1}, std::size_t{127}}) {
        bool rejected = false;
        try {
            SharedRingBuffer ring(invalid, maximum);
        } catch (const std::invalid_argument &) {
            rejected = true;
        }
        assert(rejected);
    }
    SharedRingBuffer ring(capacity, maximum);
    Message message;
    message.msg.reserve(maximum);
    assert(!ring.getNowait(message));
    std::string original(maximum, 'x');
    assert(ring.putNowait(original, 7, true, 17));
    std::fill(original.begin(), original.end(), 'z');
    assert(!ring.putNowait({}, 8, false, 18));
    assert(ring.getNowait(message));
    assert(message.msg == std::string(maximum, 'x'));
    assert(message.header.rxEpochNs == 7 && message.header.cid && message.header.generation == 17);
    assert(!ring.putNowait(std::string(maximum + 1, 'x'), 1, false, 1));
    assert(ring.empty());
    for (std::size_t i = 0; i < 10000; ++i) {
        std::string payload(i % (maximum + 1), static_cast<char>(i % 251));
        assert(ring.putNowait(payload, i, i % 2 != 0, static_cast<std::uint32_t>(i)));
        assert(ring.getNowait(message));
        assert(message.msg == payload && message.header.rxEpochNs == i && message.header.cid == (i % 2 != 0) && message.header.generation == i);
        assert(ring.empty());
    }
    assert(ring.putControl(RecordKind::BeginOverlap, 42, true));
    assert(ring.putControl(RecordKind::Subscription, 42, true, "[\"btcusdt\"]"));
    ring.close();
    assert(ring.getNowait(message) && message.header.kind == RecordKind::BeginOverlap && message.msg.empty());
    assert(ring.getNowait(message) && message.header.kind == RecordKind::Subscription && message.msg == "[\"btcusdt\"]");
    assert(!ring.getNowait(message) && ring.producerDone.load());
}

void checkPutAllocations() {
    RuntimeCfg runtime;
    runtime.streamUrls[0] = "ws://127.0.0.1/unused";
    SharedRingBuffer ring(2048, 1024);
    Client client(AssetParams{Market::Spot, StreamType::TradeStream, {"btcusdt"}, {}}, false, ring, 1, runtime);
    Message message;
    message.msg.reserve(1024);
    const std::string payload(1001, 'x');
    allocations = 0;
    for (int i = 0; i < 10000; ++i) {
        countAllocations = true;
        bool first = client.putNowait(payload, 42);
        bool full = ring.putNowait(payload, 43, true, 2);
        countAllocations = false;
        assert(first && !full && allocations == 0);
        assert(ring.getNowait(message) && message.msg == payload && message.header.rxEpochNs == 42);
    }
    countAllocations = true;
    bool control = ring.putControl(RecordKind::Reconnect, 3, false);
    countAllocations = false;
    assert(control && allocations == 0);
    assert(ring.getNowait(message) && message.header.kind == RecordKind::Reconnect);
}

void checkConcurrentChannel(
    bool pin
) {
    SharedRingBuffer ring(1024 * 1024, 1024);
    constexpr std::uint64_t count = 400000;
    std::atomic<bool> failed{false};
    std::vector<std::uint64_t> latencies;
    std::vector<std::uint64_t> putLatencies;
    latencies.reserve(count / 1024 + 1);
    putLatencies.reserve(count / 1024 + 1);
    std::uint64_t payloadBytes = 0;
    auto begin = std::chrono::steady_clock::now();
    std::thread producer([&] {
        pinThread(1, pin);
        std::array<char, 1024> payload;
        for (std::uint64_t i = 0; i < count; ++i) {
            auto length = static_cast<std::size_t>(64 + i % 960);
            std::fill_n(payload.data(), length, static_cast<char>(i % 251));
            std::memcpy(payload.data(), &i, sizeof(i));
            auto ts = epochNs();
            for (;;) {
                auto start = std::chrono::steady_clock::now();
                bool success = ring.putNowait({payload.data(), length}, ts, i % 2 != 0, static_cast<std::uint32_t>(i));
                auto end = std::chrono::steady_clock::now();
                if (success) {
                    if (i % 1024 == 0)
                        putLatencies.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count());
                    break;
                }
                std::this_thread::yield();
            }
        }
        ring.close();
    });
    std::thread consumer([&] {
        pinThread(2, pin);
        Message message;
        message.msg.reserve(1024);
        std::uint64_t expected = 0;
        for (;;) {
            if (!ring.getNowait(message)) {
                if (ring.producerDone.load(std::memory_order_acquire) && ring.empty())
                    break;
                std::this_thread::yield();
                continue;
            }
            std::uint64_t actual = 0;
            std::memcpy(&actual, message.msg.data(), sizeof(actual));
            if (actual != expected || message.msg.size() != 64 + expected % 960 || message.header.generation != expected || message.header.cid != (expected % 2 != 0))
                failed = true;
            for (std::size_t k = sizeof(actual); k < message.msg.size(); ++k)
                if (message.msg[k] != static_cast<char>(expected % 251))
                    failed = true;
            if (expected % 1024 == 0)
                latencies.push_back(epochNs() - message.header.rxEpochNs);
            payloadBytes += message.msg.size();
            ++expected;
            if (expected % 32768 == 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (expected != count)
            failed = true;
    });
    producer.join();
    consumer.join();
    assert(!failed);
    auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    std::ranges::sort(latencies);
    std::ranges::sort(putLatencies);
    std::cout << "{\"scope\":\"byte_ring_copy_with_consumer_pauses_and_clock_overhead\",\"pinned\":" << (pin ? "true" : "false") << ",\"records\":" << count << ",\"bytes\":" << payloadBytes << ",\"seconds\":" << seconds << ",\"msgPerSecond\":" << count / seconds << ",\"putP50Ns\":" << putLatencies[putLatencies.size() / 2] << ",\"putP99Ns\":" << putLatencies[putLatencies.size() * 99 / 100] << ",\"receiveP50Ns\":" << latencies[latencies.size() / 2] << ",\"receiveP99Ns\":" << latencies[latencies.size() * 99 / 100] << "}\n";
}
