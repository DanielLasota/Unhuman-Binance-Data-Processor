#include "core/SharedRingBuffer.hpp"
#include <algorithm>

SharedRingBuffer::SharedRingBuffer(
    const RuntimeCfg &cfg
)
    : batchSize(cfg.batchSize),
      slabs(cfg.slabCount + cfg.largeSlabCount),
      slabBytes(cfg.slabBytes),
      ready(std::bit_ceil(slabs.size() * 2 + 16)),
      recycle(std::bit_ceil(slabs.size())) {
    freeSlabs.reserve(slabs.size());
    freeLargeSlabs.reserve(cfg.largeSlabCount);
    for (std::uint32_t i = 0; i < slabs.size(); ++i) {
        auto &slab = slabs[i];
        slab.capacity = i < cfg.slabCount ? cfg.slabBytes : cfg.maxMessageBytes + 64;
        slab.data = std::make_unique<char[]>(slab.capacity + 64);
        if (i < cfg.slabCount)
            freeSlabs.push_back(i);
        else
            freeLargeSlabs.push_back(i);
    }
}

bool SharedRingBuffer::putNowait(
    std::string_view msg,
    std::uint64_t ts,
    bool cid,
    std::uint32_t generation
) {
    if (hasPending && (pending.count == batchSize || usedBytes + msg.size() + 64 > slabs[pending.slabId].capacity)) {
        if (!flush())
            return false;
    }
    if (!hasPending) {
        std::uint32_t id;
        while (recycle.getNowait(id)) {
            if (slabs[id].capacity == slabBytes)
                freeSlabs.push_back(id);
            else
                freeLargeSlabs.push_back(id);
        }
        auto &available = msg.size() + 64 <= slabBytes && !freeSlabs.empty() ? freeSlabs : freeLargeSlabs;
        if (available.empty() || slabs[available.back()].capacity < msg.size() + 64) {
            overruns.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        pending = {};
        pending.slabId = available.back();
        available.pop_back();
        usedBytes = 0;
        hasPending = true;
        auto occupied = slabs.size() - freeSlabs.size() - freeLargeSlabs.size();
        if (occupied > highWaterSlabs.load(std::memory_order_relaxed))
            highWaterSlabs.store(occupied, std::memory_order_relaxed);
    }
    auto &slab = slabs[pending.slabId];
    std::memcpy(slab.data.get() + usedBytes, msg.data(), msg.size());
    slab.messages[pending.count++] = {ts, pending.slabId, static_cast<std::uint32_t>(usedBytes), static_cast<std::uint32_t>(msg.size()), generation, 0, static_cast<std::uint16_t>(TimestampSource::UserRxChunk), cid, 0};
    usedBytes += msg.size() + 64;
    return true;
}

bool SharedRingBuffer::flush() {
    if (!hasPending)
        return true;
    if (!ready.putNowait(pending)) {
        overruns.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (pending.kind == RecordKind::Message) {
        received.fetch_add(pending.count, std::memory_order_relaxed);
        receivedBytes.fetch_add(usedBytes - pending.count * 64, std::memory_order_relaxed);
    }
    hasPending = false;
    return true;
}

bool SharedRingBuffer::putControl(
    RecordKind kind,
    std::uint32_t generation,
    bool cid,
    std::string_view payload
) {
    if (!flush())
        return false;
    if (!payload.empty()) {
        if (!putNowait(payload, 0, cid, generation))
            return false;
        pending.kind = kind;
        pending.generation = generation;
        pending.cid = cid;
        return flush();
    }
    BatchRef batch;
    batch.kind = kind;
    batch.generation = generation;
    batch.cid = cid;
    return ready.putNowait(batch);
}

void SharedRingBuffer::reclaim(
    std::uint32_t slabId
) {
    if (!recycle.putNowait(slabId))
        throw std::logic_error("Duplicate slab reclamation");
}
