#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>


class PointerVector {
    public:
        bool putNowait(std::string_view message, std::uint64_t ts) noexcept {
            const auto pos = write.load(std::memory_order_relaxed);
            if (pos - cachedRead == capacity) [[unlikely]] {
                cachedRead = read.load(std::memory_order_acquire);
                if (pos - cachedRead == capacity)
                    return false;
            }
            records[pos % capacity] = {message, ts};
            write.store(pos + 1, std::memory_order_release);
            return true;
        }

        bool getNowait(std::string &message, std::uint64_t &ts);

        bool empty() const noexcept {
            return read.load(std::memory_order_acquire) == write.load(std::memory_order_acquire);
        }

    private:
        struct PointerRecord {
            std::string_view message;
            std::uint64_t ts;
        };

        static constexpr std::size_t capacity = 16 * 1024 * 1024 / sizeof(PointerRecord);
        std::vector<PointerRecord> records{capacity};
        alignas(64) std::atomic<std::size_t> write{0};
        std::size_t cachedRead = 0;
        alignas(64) std::atomic<std::size_t> read{0};
};
