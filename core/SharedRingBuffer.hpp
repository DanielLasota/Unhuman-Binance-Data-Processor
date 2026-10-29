#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

enum class RecordKind : std::uint16_t {
    Message,
    BeginOverlap,
    CancelOverlap,
    Reconnect,
    Subscription
};

struct MessageHeader {
    std::uint64_t rxEpochNs;
    std::uint32_t length;
    std::uint32_t generation;
    RecordKind kind;
    bool cid;
};

struct Message {
    MessageHeader header{};
    std::string msg;
};

class SharedRingBuffer {
public:
    SharedRingBuffer(
        std::size_t capacity,
        std::size_t maxMessageBytes
    );
    bool putNowait(
        std::string_view msg,
        std::uint64_t ts,
        bool cid,
        std::uint32_t generation,
        RecordKind kind = RecordKind::Message
    ) noexcept;
    bool getNowait(Message &message);
    bool putControl(
        RecordKind kind,
        std::uint32_t generation,
        bool cid,
        std::string_view payload = {}
    ) noexcept {
        return putNowait(payload, 0, cid, generation, kind);
    }
    bool empty() const noexcept {
        return read.load(std::memory_order_acquire) == write.load(std::memory_order_acquire);
    }
    void close() noexcept {
        producerDone.store(true, std::memory_order_release);
    }
    std::atomic<bool> producerDone{false};

private:
    friend class ClientBenchmark;
    void copyIn(
        std::size_t position,
        const char *source,
        std::size_t length
    ) noexcept;
    void copyOut(
        std::size_t position,
        char *destination,
        std::size_t length
    ) const noexcept;
    const std::size_t capacity;
    const std::size_t mask;
    const std::size_t maxMessageBytes;
    std::unique_ptr<char[]> data;
    alignas(64) std::atomic<std::size_t> write{0};
    alignas(64) std::atomic<std::size_t> read{0};
    static_assert(std::atomic<std::size_t>::is_always_lock_free);
};
