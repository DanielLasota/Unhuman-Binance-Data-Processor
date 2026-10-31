#include "core/SharedRingBuffer.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <stdexcept>

SharedRingBuffer::SharedRingBuffer(
    const std::size_t capacity,
    const std::size_t maxMsgBytes
)
    : capacity(capacity),
      mask(capacity - 1),
      maxMsgBytes(maxMsgBytes) {
    if (!std::has_single_bit(capacity) || capacity <= metaSize || maxMsgBytes == 0 || maxMsgBytes > std::numeric_limits<std::uint32_t>::max() || maxMsgBytes > capacity - metaSize)
        throw std::invalid_argument("SRB capacity must be a power of two and fit the maximum message plus its metadata");
    data = std::make_unique<char[]>(capacity);
}

void SharedRingBuffer::copyIn(
    const std::size_t pos,
    const char *src,
    const std::size_t ln
) const noexcept {
    if (!ln)
        return;
    const auto offset = pos & mask;
    const auto first = std::min(ln, capacity - offset);
    std::memcpy(data.get() + offset, src, first);
    if (first < ln)
        std::memcpy(data.get(), src + first, ln - first);
}

void SharedRingBuffer::copyOut(
    const std::size_t pos,
    char *destination,
    const std::size_t ln
) const noexcept {
    if (!ln)
        return;

    const auto offset = pos & mask;
    const auto first = std::min(ln, capacity - offset);

    std::memcpy(destination, data.get() + offset, first);

    if (first < ln)
        std::memcpy(destination + first, data.get(), ln - first);
}

bool SharedRingBuffer::putNowait(
    const std::string_view msg,
    const std::uint64_t ts,
    const bool cid
) noexcept {
    if (msg.size() > maxMsgBytes)
        return false;

    const auto pos = write.load(std::memory_order_relaxed);

    const auto total = metaSize + msg.size();
    if (total > capacity - (pos - read.load(std::memory_order_acquire)))
        return false;

    const auto ln = static_cast<std::uint32_t>(msg.size());
    const auto id = static_cast<std::uint8_t>(cid);

    copyIn(pos, reinterpret_cast<const char *>(&id), sizeof(id));
    copyIn(pos + sizeof(id), reinterpret_cast<const char *>(&ts), sizeof(ts));
    copyIn(pos + sizeof(id) + sizeof(ts), reinterpret_cast<const char *>(&ln), sizeof(ln));
    copyIn(pos + metaSize, msg.data(), msg.size());

    write.store(pos + total, std::memory_order_release);

    return true;
}

bool SharedRingBuffer::getNowait(
    std::string &msg,
    std::uint64_t &ts,
    bool &cid
) {
    const auto pos = read.load(std::memory_order_relaxed);

    if (pos == write.load(std::memory_order_acquire))
        return false;

    std::uint8_t id;
    std::uint32_t ln;

    copyOut(pos, reinterpret_cast<char *>(&id), sizeof(id));
    copyOut(pos + sizeof(id), reinterpret_cast<char *>(&ts), sizeof(ts));
    copyOut(pos + sizeof(id) + sizeof(ts), reinterpret_cast<char *>(&ln), sizeof(ln));

    msg.resize(ln);
    copyOut(pos + metaSize, msg.data(), ln);
    cid = id != 0;

    read.store(pos + metaSize + ln, std::memory_order_release);

    return true;
}
