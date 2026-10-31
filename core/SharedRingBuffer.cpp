#include "core/SharedRingBuffer.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <stdexcept>

SharedRingBuffer::SharedRingBuffer(
    std::size_t capacity,
    std::size_t maxMessageBytes
)
    : capacity(capacity),
      mask(capacity - 1),
      maxMessageBytes(maxMessageBytes) {
    if (!std::has_single_bit(capacity) || capacity <= metaSize || maxMessageBytes == 0 || maxMessageBytes > std::numeric_limits<std::uint32_t>::max() || maxMessageBytes > capacity - metaSize)
        throw std::invalid_argument("SRB capacity must be a power of two and fit the maximum message plus its metadata");
    data = std::make_unique<char[]>(capacity);
}

void SharedRingBuffer::copyIn(
    std::size_t position,
    const char *source,
    std::size_t length
) noexcept {
    if (!length)
        return;
    auto offset = position & mask;
    auto first = std::min(length, capacity - offset);
    std::memcpy(data.get() + offset, source, first);
    if (first < length)
        std::memcpy(data.get(), source + first, length - first);
}

void SharedRingBuffer::copyOut(
    std::size_t position,
    char *destination,
    std::size_t length
) const noexcept {
    if (!length)
        return;
    auto offset = position & mask;
    auto first = std::min(length, capacity - offset);
    std::memcpy(destination, data.get() + offset, first);
    if (first < length)
        std::memcpy(destination + first, data.get(), length - first);
}

bool SharedRingBuffer::putNowait(
    std::string_view msg,
    std::uint64_t ts,
    bool cid
) noexcept {
    if (msg.size() > maxMessageBytes)
        return false;
    auto position = write.load(std::memory_order_relaxed);
    auto total = metaSize + msg.size();
    if (total > capacity - (position - read.load(std::memory_order_acquire)))
        return false;
    auto length = static_cast<std::uint32_t>(msg.size());
    auto id = static_cast<std::uint8_t>(cid);
    copyIn(position, reinterpret_cast<const char *>(&id), sizeof(id));
    copyIn(position + sizeof(id), reinterpret_cast<const char *>(&ts), sizeof(ts));
    copyIn(position + sizeof(id) + sizeof(ts), reinterpret_cast<const char *>(&length), sizeof(length));
    copyIn(position + metaSize, msg.data(), msg.size());
    write.store(position + total, std::memory_order_release);
    return true;
}

bool SharedRingBuffer::getNowait(
    std::string &msg,
    std::uint64_t &ts,
    bool &cid
) {
    auto position = read.load(std::memory_order_relaxed);
    if (position == write.load(std::memory_order_acquire))
        return false;
    std::uint8_t id;
    std::uint32_t length;
    copyOut(position, reinterpret_cast<char *>(&id), sizeof(id));
    copyOut(position + sizeof(id), reinterpret_cast<char *>(&ts), sizeof(ts));
    copyOut(position + sizeof(id) + sizeof(ts), reinterpret_cast<char *>(&length), sizeof(length));
    msg.resize(length);
    copyOut(position + metaSize, msg.data(), length);
    cid = id != 0;
    read.store(position + metaSize + length, std::memory_order_release);
    return true;
}
