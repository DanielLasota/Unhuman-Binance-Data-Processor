#pragma once

#include "enums/Market.hpp"
#include "enums/StreamType.hpp"
#include <atomic>
#include <stdexcept>

inline std::size_t apSrbIdx(
    Market m,
    const StreamType st
) {
    if (m < Market::Spot || m > Market::CoinMFutures || (st != StreamType::TradeStream && st != StreamType::DifferenceDepthStream))
        throw std::invalid_argument("Invalid stream lane");
    return static_cast<std::size_t>(m) - 1 + (st == StreamType::TradeStream ? 0 : 3);
}

struct QueueFlags {
    std::atomic<bool> reconnect{false};
    std::atomic<bool> didWsSwitch{false};
    std::atomic<bool> setSwitchingWsMode{false};
    std::atomic<bool> reset{false};
};
