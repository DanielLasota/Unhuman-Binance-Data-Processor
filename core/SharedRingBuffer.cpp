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
    if (!std::has_single_bit(capacity) || capacity <= sizeof(MessageHeader) || maxMessageBytes == 0 || maxMessageBytes > std::numeric_limits<std::uint32_t>::max() || maxMessageBytes > capacity - sizeof(MessageHeader))
        throw std::invalid_argument("SRB capacity must be a power of two and fit the maximum message plus its header");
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
    bool cid,
    std::uint32_t generation,
    RecordKind kind
) noexcept {
    if (msg.size() > maxMessageBytes)
        return false;
    auto position = write.load(std::memory_order_relaxed);
    auto length = sizeof(MessageHeader) + msg.size();
    if (length > capacity - (position - read.load(std::memory_order_acquire)))
        return false;
    MessageHeader header{ts, static_cast<std::uint32_t>(msg.size()), generation, kind, cid};
    copyIn(position, reinterpret_cast<const char *>(&header), sizeof(header));
    copyIn(position + sizeof(header), msg.data(), msg.size());
    write.store(position + length, std::memory_order_release);
    return true;
}

bool SharedRingBuffer::getNowait(
    Message &message
) {
    auto position = read.load(std::memory_order_relaxed);
    if (position == write.load(std::memory_order_acquire))
        return false;
    MessageHeader header;
    copyOut(position, reinterpret_cast<char *>(&header), sizeof(header));
    message.msg.resize(header.length);
    copyOut(position + sizeof(header), message.msg.data(), header.length);
    message.header = header;
    read.store(position + sizeof(header) + header.length, std::memory_order_release);
    return true;
}
