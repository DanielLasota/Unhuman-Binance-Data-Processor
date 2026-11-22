#include "core/Client.hpp"
#include "core/QMsg.hpp"
#include "utils/Runtime.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>
#include <deque>
#include <random>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <malloc.h>
#endif


thread_local bool countAllocations = false;
thread_local std::size_t allocations = 0;

void *operator new(std::size_t size) {
    if (countAllocations)
        ++allocations;
    if (auto *memory = std::malloc(size ? size : 1))
        return memory;
    throw std::bad_alloc();
}
void *operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete(void *memory) noexcept {
    std::free(memory);
}
void operator delete[](void *memory) noexcept {
    std::free(memory);
}
void operator delete(void *memory, std::size_t) noexcept {
    std::free(memory);
}
void operator delete[](void *memory, std::size_t) noexcept {
    std::free(memory);
}
void *operator new(std::size_t size, std::align_val_t alignment) {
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
void *operator new[](std::size_t size, std::align_val_t alignment) {
    return ::operator new(size, alignment);
}
void operator delete(void *memory, std::align_val_t) noexcept {
#ifdef _WIN32
    _aligned_free(memory);
#else
    std::free(memory);
#endif
}
void operator delete[](void *memory, std::align_val_t alignment) noexcept {
    ::operator delete(memory, alignment);
}
void operator delete(void *memory, std::size_t, std::align_val_t alignment) noexcept {
    ::operator delete(memory, alignment);
}
void operator delete[](void *memory, std::size_t, std::align_val_t alignment) noexcept {
    ::operator delete(memory, alignment);
}

void checkRing() {
    constexpr std::size_t capacity = 128;
    constexpr auto maximum = capacity - SRB::metaSize;
    for (auto invalid : {std::size_t{0}, std::size_t{1}, std::size_t{127}}) {
        bool rejected = false;
        try {
            SRB ring(invalid);
        } catch (const std::invalid_argument &) {
            rejected = true;
        }
        assert(rejected);
    }
    SRB ring(capacity);
    std::string msg;
    std::uint64_t ts = 0;
    bool cid = false;
    msg.reserve(maximum);
    assert(!ring.getNowait(msg, ts, cid));
    std::string original(maximum, 'x');
    assert(ring.putNowait(original, 7, true));
    std::fill(original.begin(), original.end(), 'z');
    assert(!ring.putNowait({}, 8, false));
    assert(ring.getNowait(msg, ts, cid));
    assert(msg == std::string(maximum, 'x'));
    assert(ts == 7 && cid);
    assert(!ring.putNowait(std::string(maximum + 1, 'x'), 1, false));
    assert(ring.empty());
    for (std::size_t i = 0; i < 10000; ++i) {
        std::string payload(i % (maximum + 1), static_cast<char>(i % 251));
        assert(ring.putNowait(payload, i, i % 2 != 0));
        assert(ring.getNowait(msg, ts, cid));
        assert(msg == payload && ts == i && cid == (i % 2 != 0));
        assert(ring.empty());
    }
    assert(ring.putNowait({}, 42, true));
    assert(ring.putNowait("pending", 43, false));
    ring.close();
    assert(ring.getNowait(msg, ts, cid) && msg.empty() && ts == 42 && cid);
    assert(ring.getNowait(msg, ts, cid) && msg == "pending" && ts == 43 && !cid);
    assert(!ring.getNowait(msg, ts, cid) && ring.producerDone.load());
    SRB largeRing(8 * 1024 * 1024);
    const std::string largePayload(5 * 1024 * 1024, 'y');
    for (int i = 0; i < 3; ++i) {
        assert(largeRing.putNowait(largePayload, 99, true));
        assert(!largeRing.putNowait(largePayload, 100, false));
        assert(largeRing.getNowait(msg, ts, cid));
        assert(msg == largePayload && ts == 99 && cid);
        assert(largeRing.empty());
    }
}

void checkPutAllocations() {
    sCfg sCfg;
    sCfg.srbCapacityBytes = 2048;
    sCfg.connTimeOutS = 15;
    sCfg.uploadRetryIntervalS = 5;
    sCfg.emergencyRetryIntervalS = 3600;
    sCfg.downstreamCpu = 0;
    sCfg.cliCpus = {1, 1, 1, 1, 1, 1};
    SRB ring(2048);
    Client client(AssetParams{Market::Spot, StreamType::TradeStream, {"btcusdt"}, {}}, false, ring, sCfg);
    std::string msg;
    std::uint64_t ts = 0;
    bool cid = false;
    msg.reserve(1024);
    const std::string payload(1024, 'x');
    allocations = 0;
    for (int i = 0; i < 10000; ++i) {
        countAllocations = true;
        bool first = client.putNowait(payload, 42);
        bool full = ring.putNowait(payload, 43, true);
        countAllocations = false;
        assert(first && !full && allocations == 0);
        assert(ring.getNowait(msg, ts, cid) && msg == payload && ts == 42);
    }
}

void checkReferenceRing() {
    std::mt19937_64 random(826493);
    for (std::size_t capacity : {16, 32, 128, 512, 4096}) {
        SRB ring(capacity);
        std::deque<QMsg> expected;
        std::size_t used = 0;
        std::string msg;
        std::uint64_t ts;
        bool cid;
        auto consume = [&] {
            const bool available = !expected.empty();
            assert(ring.peekTimestamp(ts) == available);
            if (available) {
                assert(ts == expected.front().ts);
                assert(ring.peekTimestamp(ts) && ts == expected.front().ts);
            }
            assert(ring.getNowait(msg, ts, cid) == available);
            if (available) {
                assert(msg == expected.front().msg && ts == expected.front().ts && cid == (ts % 2 != 0));
                used -= SRB::metaSize + msg.size();
                expected.pop_front();
            }
            assert(ring.empty() == expected.empty());
        };
        for (std::uint64_t i = 0; i < 100000; ++i) {
            if (random() % 3 == 0) {
                consume();
                continue;
            }
            const std::string payload(random() % (capacity + 1), static_cast<char>(i % 251));
            const bool fits = payload.size() + SRB::metaSize <= capacity - used;
            assert(ring.putNowait(payload, i, i % 2 != 0) == fits);
            if (fits) {
                used += SRB::metaSize + payload.size();
                expected.push_back({payload, i});
            }
        }
        ring.close();
        while (!expected.empty())
            consume();
        consume();
    }
}

void checkProducerHandoff() {
    SRB ring(512);
    std::atomic<bool> failed{false};
    std::thread consumer([&] {
        std::string msg;
        std::uint64_t ts;
        bool cid;
        for (std::uint64_t i = 0; i < 20000; ++i) {
            while (!ring.getNowait(msg, ts, cid))
                std::this_thread::yield();
            if (ts != i || msg != std::to_string(i) || cid != (i % 2 != 0))
                failed.store(true);
        }
    });
    for (std::uint64_t generation = 0; generation < 20; ++generation) {
        std::thread producer([&] {
            for (std::uint64_t i = generation * 1000; i < (generation + 1) * 1000; ++i) {
                const auto msg = std::to_string(i);
                while (!ring.putNowait(msg, i, i % 2 != 0))
                    std::this_thread::yield();
            }
        });
        producer.join();
    }
    ring.close();
    consumer.join();
    assert(!failed.load() && ring.empty());
}

void checkConcurrentChannel(bool pin) {
    SRB ring(1024 * 1024);
    constexpr std::uint64_t count = 400000;
    std::atomic<bool> failed{false};
    std::vector<std::uint64_t> latencies;
    std::vector<std::uint64_t> putLatencies;
    latencies.reserve(count / 1024 + 1);
    putLatencies.reserve(count / 1024 + 1);
    std::uint64_t payloadBytes = 0;
    auto begin = std::chrono::steady_clock::now();
    std::thread producer([&] {
        if (pin)
            pinThread(1);
        std::array<char, 1024> payload;
        for (std::uint64_t i = 0; i < count; ++i) {
            auto length = static_cast<std::size_t>(64 + i % 960);
            std::fill_n(payload.data(), length, static_cast<char>(i % 251));
            std::memcpy(payload.data(), &i, sizeof(i));
            auto ts = epochNs();
            for (;;) {
                auto start = std::chrono::steady_clock::now();
                bool success = ring.putNowait({payload.data(), length}, ts, i % 2 != 0);
                auto end = std::chrono::steady_clock::now();
                if (success) {
                    if (i % 1024 == 0)
                        putLatencies.push_back(
                            std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count()
                        );
                    break;
                }
                std::this_thread::yield();
            }
        }
        ring.close();
    });
    std::thread consumer([&] {
        if (pin)
            pinThread(2);
        std::string msg;
        std::uint64_t ts = 0;
        bool cid = false;
        msg.reserve(1024);
        std::uint64_t expected = 0;
        for (;;) {
            if (!ring.getNowait(msg, ts, cid)) {
                if (ring.producerDone.load(std::memory_order_acquire) && ring.empty())
                    break;
                std::this_thread::yield();
                continue;
            }
            std::uint64_t actual = 0;
            std::memcpy(&actual, msg.data(), sizeof(actual));
            if (actual != expected || msg.size() != 64 + expected % 960 || !ts || cid != (expected % 2 != 0))
                failed = true;
            for (std::size_t k = sizeof(actual); k < msg.size(); ++k)
                if (msg[k] != static_cast<char>(expected % 251))
                    failed = true;
            if (expected % 1024 == 0)
                latencies.push_back(epochNs() - ts);
            payloadBytes += msg.size();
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
    std::cout << "{\"scope\":\"byte_ring_copy_with_consumer_pauses_and_clock_overhead\",\"pinned\":"
              << (pin ? "true" : "false") << ",\"records\":" << count << ",\"bytes\":" << payloadBytes
              << ",\"seconds\":" << seconds << ",\"msgPerSecond\":" << count / seconds
              << ",\"putP50Ns\":" << putLatencies[putLatencies.size() / 2]
              << ",\"putP99Ns\":" << putLatencies[putLatencies.size() * 99 / 100]
              << ",\"receiveP50Ns\":" << latencies[latencies.size() / 2]
              << ",\"receiveP99Ns\":" << latencies[latencies.size() * 99 / 100] << "}\n";
}

void checkClientFailure() {
    sCfg cfg;
    cfg.srbCapacityBytes = 128;
    cfg.connTimeOutS = 15;
    cfg.uploadRetryIntervalS = 5;
    cfg.emergencyRetryIntervalS = 3600;
    cfg.downstreamCpu = 0;
    cfg.cliCpus.fill(-1);
    SRB ring(cfg.srbCapacityBytes);
    Client client(AssetParams{Market::Spot, StreamType::TradeStream, {"btcusdt"}, {}}, false, ring, cfg);
    client.rethrowIfFailed();
    client.run();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    bool observed = false;
    while (!observed && std::chrono::steady_clock::now() < deadline) {
        try {
            client.rethrowIfFailed();
        } catch (const std::invalid_argument &) {
            observed = true;
        }
        std::this_thread::yield();
    }
    assert(observed);
    bool closeFailed = false;
    try {
        client.close();
    } catch (const std::invalid_argument &) {
        closeFailed = true;
    }
    assert(closeFailed && !client.isOpen() && ring.empty());
}

int main() {
    checkRing();
    checkReferenceRing();
    checkPutAllocations();
    checkProducerHandoff();
    checkConcurrentChannel(false);
    checkClientFailure();
    std::cout << "SRB boundaries, reference FIFO, allocation, handoff and concurrent checks passed\n";
}
