#pragma once

#include "enums/Market.hpp"
#include "enums/StreamType.hpp"
#include <atomic>
#include <cstddef>
#include <stdexcept>

inline std::size_t apSrbIdx(
    Market market,
    const StreamType streamType
) {
    if (market < Market::Spot || market > Market::CoinMFutures || (streamType != StreamType::TradeStream && streamType != StreamType::DifferenceDepthStream))
        throw std::invalid_argument("Invalid stream lane");
    return static_cast<std::size_t>(market) - 1 + (streamType == StreamType::TradeStream ? 0 : 3);
}

struct QueueFlags {
    std::atomic<bool> reconnect{false};
    std::atomic<bool> didWsSwitch{false};
    std::atomic<bool> setSwitchingWsMode{false};
    std::atomic<bool> reset{false};
};
