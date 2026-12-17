#pragma once

#include "enums/Market.hpp"
#include "enums/StreamType.hpp"
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>


inline std::size_t apSrbIdx(Market m, const StreamType st) {
    if (m < Market::Spot || m > Market::CoinMFutures ||
        (st != StreamType::TradeStream && st != StreamType::DifferenceDepthStream))
        throw std::invalid_argument("Invalid stream lane");
    return static_cast<std::size_t>(m) - 1 + (st == StreamType::TradeStream ? 0 : 3);
}

class SRB {
    public:
        static constexpr std::size_t metaSize = sizeof(std::uint64_t) + sizeof(std::uint32_t);

        explicit SRB(std::size_t capacity); //todo: add const std::size_t maxMsgBytes

        [[gnu::always_inline]] bool putNowait(const std::string_view msg, const std::uint64_t ts) noexcept {
            const auto pos = write.load(std::memory_order_relaxed);

            if (msg.size() > capacity - metaSize) [[unlikely]] {
                rejectedUsedBytes = pos - read.load(std::memory_order_acquire);
                return false;
            }
            const auto total = metaSize + msg.size();
            const auto freeBytes = capacity - (pos - cachedRead);
            if (total > freeBytes) [[unlikely]] {
                const auto readPos = read.load(std::memory_order_acquire);
                if (total > capacity - (pos - readPos)) {
                    rejectedUsedBytes = pos - readPos;
                    return false;
                }
                cachedRead = readPos;
            }

            const auto offset = pos & mask;
            const auto remaining = capacity - offset;
            if (total <= remaining) [[likely]] {
                const auto ln = static_cast<std::uint32_t>(msg.size());
                auto *destination = data.get() + offset;
                std::memcpy(destination, &ts, sizeof(ts));
                std::memcpy(destination + sizeof(ts), &ln, sizeof(ln));
                if (msg.size() - 160 <= 16) {
                    if (remaining > 896 && freeBytes >= 960) [[likely]] {
                        __builtin_prefetch(destination + 768, 1, 3);
                        __builtin_prefetch(destination + 832, 1, 3);
                        __builtin_prefetch(destination + 896, 1, 3);
                    }
#pragma clang loop unroll(full)
                    for (std::size_t i = 0; i < 160; i += 32)
                        std::memcpy(destination + metaSize + i, msg.data() + i, 32);
                    std::memcpy(destination + total - 16, msg.data() + msg.size() - 16, 16);
                } else if (ln >= 256) {
                    copyLarge(destination + metaSize, msg.data(), ln);
                } else if (ln) {
                    std::memcpy(destination + metaSize, msg.data(), ln);
                }
            } else {
                putWrapped(pos, msg, ts);
            }

            write.store(pos + total, std::memory_order_release);

            return true;
        }

        std::string rejectionDetails(std::size_t messageBytes) const;
        std::string sample() const;

        bool getNowait(std::string &msg, std::uint64_t &ts);

        std::size_t publishedPosition() const noexcept {
            return write.load(std::memory_order_relaxed);
        }

        std::size_t consumedPosition() const noexcept {
            return read.load(std::memory_order_relaxed);
        }

        bool peekTimestamp(std::uint64_t &ts) const noexcept;

        bool empty() const noexcept {
            return read.load(std::memory_order_acquire) == write.load(std::memory_order_acquire);
        }

        void close() noexcept {
            producerDone.store(true, std::memory_order_release);
        }
        std::atomic<bool> producerDone{false};

    private:
        friend class ClientBenchmark;

        [[gnu::always_inline]] static void copyLarge(char *destination, const char *source, std::uint32_t ln) noexcept {
#pragma clang loop unroll(disable)
            while (ln >= 640) {
                __builtin_prefetch(destination + 512, 1, 3);
                __builtin_prefetch(destination + 576, 1, 3);
                std::memcpy(destination, source, 128);
                destination += 128;
                source += 128;
                ln -= 128;
            }
#pragma clang loop unroll(disable)
            while (ln > 64) {
                std::memcpy(destination, source, 64);
                destination += 64;
                source += 64;
                ln -= 64;
            }
            std::memcpy(destination + ln - 64, source + ln - 64, 64);
        }

        void putWrapped(std::size_t pos, std::string_view msg, std::uint64_t ts) noexcept;

        void copyPayload(std::size_t pos, std::string &msg, std::uint32_t ln) const;

        void copyIn(std::size_t pos, const char *src, std::size_t ln) const noexcept;

        void copyOut(std::size_t pos, char *destination, std::size_t ln) const noexcept;

        const std::size_t capacity;
        const std::size_t mask;
        std::unique_ptr<char[]> data;

        alignas(64) std::atomic<std::size_t> write{0};
        std::size_t cachedRead = 0;
        std::size_t rejectedUsedBytes = 0;
        alignas(64) std::atomic<std::size_t> read{0};
        alignas(64) std::size_t cachedWrite = 0;

        static_assert(std::atomic<std::size_t>::is_always_lock_free);
};
