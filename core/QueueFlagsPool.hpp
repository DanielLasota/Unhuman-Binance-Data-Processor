#pragma once

#include "enums/DataSinkCfg.hpp"
#include "enums/StreamType.hpp"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

inline std::size_t apChannelIdx(
    Market market,
    StreamType streamType
) {
    if (market < Market::Spot || market > Market::CoinMFutures || (streamType != StreamType::TradeStream && streamType != StreamType::DifferenceDepthStream))
        throw std::invalid_argument("Invalid stream lane");
    return static_cast<std::size_t>(market) - 1 + (streamType == StreamType::TradeStream ? 0 : 3);
}

struct QueueFlags {
    std::atomic<std::uint32_t> reconnectGeneration{0};
    std::atomic<std::uint32_t> didWsSwitch{0};
    std::atomic<std::uint32_t> setSwitchingWsMode{0};
};

class QueueFlagsPool {
public:
    explicit QueueFlagsPool(
        const DataSinkCfg &
    ) {
    }
    QueueFlags &getFlags(
        Market market,
        StreamType streamType
    ) {
        return flags[apChannelIdx(market, streamType)];
    }

private:
    std::array<QueueFlags, 6> flags;
};
