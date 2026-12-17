#include "core/SRB.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <format>
#include <limits>
#include <stdexcept>


SRB::SRB(const std::size_t capacity):
    capacity(capacity),
    mask(capacity - 1) {
    if (!std::has_single_bit(capacity) || capacity <= metaSize ||
        capacity - metaSize > std::numeric_limits<std::uint32_t>::max())
        throw std::invalid_argument("SRB capacity must be a power of two between 16 bytes and 4 GiB");
    data = std::make_unique<char[]>(capacity);
}

std::string SRB::rejectionDetails(std::size_t messageBytes) const {
    return std::format(
        "reason={} srbUsedBytes={} srbCapacityBytes={} rejectedMessageBytes={} metadataBytes={}",
        messageBytes > capacity - metaSize ? "oversized" : "insufficientSpace",
        rejectedUsedBytes,
        capacity,
        messageBytes,
        metaSize
    );
}

std::string SRB::sample() const {
    const auto consumed = read.load(std::memory_order_acquire);
    const auto produced = write.load(std::memory_order_acquire);
    const auto used = produced - consumed;
    const bool stable = consumed == read.load(std::memory_order_acquire) && used <= capacity;
    return std::format(
        " sampledUsedBytes={} capacityBytes={} consumed={} produced={} producerDone={}",
        stable ? std::to_string(used) : "unstable",
        capacity,
        consumed,
        produced,
        producerDone.load(std::memory_order_acquire)
    );
}

void SRB::copyIn(const std::size_t pos, const char *src, const std::size_t ln) const noexcept {
    if (!ln)
        return;
    const auto offset = pos & mask;
    const auto first = std::min(ln, capacity - offset);
    std::memcpy(data.get() + offset, src, first);
    if (first < ln)
        std::memcpy(data.get(), src + first, ln - first);
}

void SRB::copyOut(const std::size_t pos, char *destination, const std::size_t ln) const noexcept {
    if (!ln)
        return;

    const auto offset = pos & mask;
    const auto first = std::min(ln, capacity - offset);

    std::memcpy(destination, data.get() + offset, first);

    if (first < ln)
        std::memcpy(destination + first, data.get(), ln - first);
}

void SRB::putWrapped(const std::size_t pos, const std::string_view msg, const std::uint64_t ts) noexcept {
    const auto ln = static_cast<std::uint32_t>(msg.size());
    copyIn(pos, reinterpret_cast<const char *>(&ts), sizeof(ts));
    copyIn(pos + sizeof(ts), reinterpret_cast<const char *>(&ln), sizeof(ln));
    copyIn(pos + metaSize, msg.data(), msg.size());
}

void SRB::copyPayload(const std::size_t pos, std::string &msg, const std::uint32_t ln) const {
    msg.resize_and_overwrite(ln, [&](char *destination, std::size_t) noexcept {
        copyOut(pos + metaSize, destination, ln);
        return ln;
    });
}

bool SRB::getNowait(std::string &msg, std::uint64_t &ts) {
    const auto pos = read.load(std::memory_order_relaxed);

    if (pos == cachedWrite) {
        cachedWrite = write.load(std::memory_order_acquire);
        if (pos == cachedWrite)
            return false;
    }

    const auto offset = pos & mask;
    const auto remaining = capacity - offset;
    std::uint32_t ln;
    if (remaining >= metaSize) [[likely]] {
        const auto *record = data.get() + offset;
        std::memcpy(&ts, record, sizeof(ts));
        std::memcpy(&ln, record + sizeof(ts), sizeof(ln));
        if (ln <= remaining - metaSize) [[likely]] {
            if (ln - 160u <= 16u) [[likely]] {
                if (remaining > 2176 && cachedWrite - pos > 2176) {
                    __builtin_prefetch(record + 2048, 0, 3);
                    __builtin_prefetch(record + 2112, 0, 3);
                    __builtin_prefetch(record + 2176, 0, 3);
                }
                msg.resize_and_overwrite(ln, [&](char *destination, std::size_t) noexcept {
                    std::memcpy(destination, record + metaSize, 160);
                    std::memcpy(destination + ln - 16, record + metaSize + ln - 16, 16);
                    return ln;
                });
            } else {
                msg.assign(record + metaSize, ln);
            }
        } else {
            copyPayload(pos, msg, ln);
        }
    } else {
        copyOut(pos, reinterpret_cast<char *>(&ts), sizeof(ts));
        copyOut(pos + sizeof(ts), reinterpret_cast<char *>(&ln), sizeof(ln));
        copyPayload(pos, msg, ln);
    }

    read.store(pos + metaSize + ln, std::memory_order_release);

    return true;
}

bool SRB::peekTimestamp(std::uint64_t &ts) const noexcept {
    const auto pos = read.load(std::memory_order_relaxed);
    if (pos == write.load(std::memory_order_acquire))
        return false;
    copyOut(pos, reinterpret_cast<char *>(&ts), sizeof(ts));
    return true;
}
