#include "PointerVector.hpp"


bool PointerVector::getNowait(std::string &message, std::uint64_t &ts) {
    const auto pos = read.load(std::memory_order_relaxed);
    if (pos == write.load(std::memory_order_acquire))
        return false;
    const auto &record = records[pos % capacity];
    message.assign(record.message);
    ts = record.ts;
    read.store(pos + 1, std::memory_order_release);
    return true;
}
