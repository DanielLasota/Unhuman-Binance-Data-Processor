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
        static constexpr std::size_t metaSize = sizeof(std::uint8_t) + sizeof(std::uint64_t) + sizeof(std::uint32_t);

        explicit SRB(std::size_t capacity); //todo: add const std::size_t maxMsgBytes

        bool putNowait(const std::string_view msg, const std::uint64_t ts, const bool cid) noexcept {
            const auto pos = write.load(std::memory_order_relaxed);

            if (msg.size() > capacity - metaSize)
                return false;
            const auto total = metaSize + msg.size();
            if (total > capacity - (pos - cachedRead)) [[unlikely]] {
                const auto readPos = read.load(std::memory_order_acquire);
                if (total > capacity - (pos - readPos))
                    return false;
                cachedRead = readPos;
            }

            const auto offset = pos & mask;
            if (total <= capacity - offset) [[likely]] {
                const auto ln = static_cast<std::uint32_t>(msg.size());
                const auto id = static_cast<std::uint8_t>(cid);
                auto *destination = data.get() + offset;
                std::memcpy(destination, &id, sizeof(id));
                std::memcpy(destination + sizeof(id), &ts, sizeof(ts));
                std::memcpy(destination + sizeof(id) + sizeof(ts), &ln, sizeof(ln));
                if (ln)
                    std::memcpy(destination + metaSize, msg.data(), ln);
            } else {
                putWrapped(pos, msg, ts, cid);
            }

            write.store(pos + total, std::memory_order_release);

            return true;
        }

        bool getNowait(std::string &msg, std::uint64_t &ts, bool &cid);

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

        void putWrapped(std::size_t pos, std::string_view msg, std::uint64_t ts, bool cid) noexcept;

        void copyIn(std::size_t pos, const char *src, std::size_t ln) const noexcept;

        void copyOut(std::size_t pos, char *destination, std::size_t ln) const noexcept;

        const std::size_t capacity;
        const std::size_t mask;
        std::unique_ptr<char[]> data;

        alignas(64) std::atomic<std::size_t> write{0};
        std::size_t cachedRead = 0;
        alignas(64) std::atomic<std::size_t> read{0};

        static_assert(std::atomic<std::size_t>::is_always_lock_free);
};
