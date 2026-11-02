#pragma once

#include "enums/Market.hpp"
#include "enums/StreamType.hpp"
#include <atomic>
#include <cstdint>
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

        SRB(std::size_t capacity, std::size_t maxMsgBytes);

        bool putNowait(std::string_view msg, std::uint64_t ts, bool cid) noexcept;

        bool getNowait(std::string &msg, std::uint64_t &ts, bool &cid);

        bool empty() const noexcept {
            return read.load(std::memory_order_acquire) == write.load(std::memory_order_acquire);
        }

        void close() noexcept {
            producerDone.store(true, std::memory_order_release);
        }
        std::atomic<bool> producerDone{false};

    private:
        friend class ClientBenchmark;

        void copyIn(std::size_t pos, const char *src, std::size_t ln) const noexcept;

        void copyOut(std::size_t pos, char *destination, std::size_t ln) const noexcept;

        const std::size_t capacity;
        const std::size_t mask;
        const std::size_t maxMsgBytes;
        std::unique_ptr<char[]> data;

        alignas(64) std::atomic<std::size_t> write{0};
        alignas(64) std::atomic<std::size_t> read{0};

        static_assert(std::atomic<std::size_t>::is_always_lock_free);
};
