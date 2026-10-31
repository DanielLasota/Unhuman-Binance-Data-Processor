#pragma once

#include "enums/DataSinkCfg.hpp"
#include "enums/StreamType.hpp"
#include <array>
#include <atomic>
#include <cstddef>
#include <string>
#include <vector>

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
    std::vector<std::string> pairs;
    bool cid = false;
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
        return flags[apSrbIdx(market, streamType)];
    }

private:
    std::array<QueueFlags, 6> flags;
};
