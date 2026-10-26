#pragma once

#include "core/SpscRingBuffer.hpp"
#include "enums/RuntimeCfg.hpp"
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

enum class TimestampSource : std::uint16_t {
    UserRxChunk = 1
};
enum class RecordKind : std::uint16_t {
    Message,
    BeginOverlap,
    CancelOverlap,
    Reconnect,
    Subscription
};

struct MsgRef {
    std::uint64_t rxEpochNs = 0;
    std::uint32_t slabId = 0;
    std::uint32_t offset = 0;
    std::uint32_t length = 0;
    std::uint32_t connectionGeneration = 0;
    std::uint32_t instrumentId = 0;
    std::uint16_t flags = 0;
    bool cid = false;
    std::uint8_t reserved = 0;
};
static_assert(sizeof(MsgRef) == 32);

struct BatchRef {
    std::uint32_t slabId = 0;
    std::uint32_t count = 0;
    std::uint64_t accepted = 0;
    RecordKind kind = RecordKind::Message;
    std::uint32_t generation = 0;
    bool cid = false;
};

struct Slab {
    std::unique_ptr<char[]> data;
    std::size_t capacity = 0;
    std::array<MsgRef, 64> messages{};
    std::array<std::string_view, 64> pairs{};
};

class SharedRingBuffer {
public:
    explicit SharedRingBuffer(const RuntimeCfg &cfg);
    bool putNowait(
        std::string_view msg,
        std::uint64_t ts,
        bool cid,
        std::uint32_t generation
    );
    bool flush();
    bool putControl(
        RecordKind kind,
        std::uint32_t generation,
        bool cid,
        std::string_view payload = {}
    );
    bool getNowait(
        BatchRef &batch
    ) {
        return ready.getNowait(batch);
    }
    void reclaim(std::uint32_t slabId);
    void close() {
        if (!flush())
            throw std::runtime_error("Cannot publish final batch");
        producerDone.store(true, std::memory_order_release);
    }
    bool empty() const {
        return ready.empty();
    }
    Slab &getSlab(
        std::uint32_t slabId
    ) {
        return slabs.at(slabId);
    }
    std::string_view view(
        const MsgRef &msg
    ) const {
        return {slabs[msg.slabId].data.get() + msg.offset, msg.length};
    }
    std::size_t capacity() const {
        return slabs.size();
    }
    std::atomic<bool> producerDone{false};
    std::atomic<std::uint64_t> received{0};
    std::atomic<std::uint64_t> receivedBytes{0};
    std::atomic<std::uint64_t> overruns{0};
    std::atomic<std::size_t> highWaterSlabs{0};

private:
    const std::size_t batchSize;
    std::vector<Slab> slabs;
    std::vector<std::uint32_t> freeSlabs;
    std::vector<std::uint32_t> freeLargeSlabs;
    const std::size_t slabBytes;
    SpscRingBuffer<BatchRef> ready;
    SpscRingBuffer<std::uint32_t> recycle;
    BatchRef pending{};
    std::size_t usedBytes = 0;
    bool hasPending = false;
};
