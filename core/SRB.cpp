#include "core/SRB.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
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

void SRB::putWrapped(const std::size_t pos, const std::string_view msg, const std::uint64_t ts, const bool cid) noexcept {
    const auto ln = static_cast<std::uint32_t>(msg.size());
    const auto id = static_cast<std::uint8_t>(cid);
    copyIn(pos, reinterpret_cast<const char *>(&id), sizeof(id));
    copyIn(pos + sizeof(id), reinterpret_cast<const char *>(&ts), sizeof(ts));
    copyIn(pos + sizeof(id) + sizeof(ts), reinterpret_cast<const char *>(&ln), sizeof(ln));
    copyIn(pos + metaSize, msg.data(), msg.size());
}

bool SRB::getNowait(std::string &msg, std::uint64_t &ts, bool &cid) {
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

bool SRB::peekTimestamp(std::uint64_t &ts) const noexcept {
    const auto pos = read.load(std::memory_order_relaxed);
    if (pos == write.load(std::memory_order_acquire))
        return false;
    copyOut(pos + sizeof(std::uint8_t), reinterpret_cast<char *>(&ts), sizeof(ts));
    return true;
}
