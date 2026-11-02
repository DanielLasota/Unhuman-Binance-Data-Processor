#pragma once

#include "core/DifferenceDepthQueue.hpp"
#include "core/TradeQueue.hpp"
#include "enums/DataSinkCfg.hpp"
#include <map>
#include <variant>


class QueuePoolDataSink {
    public:
        using Queue = std::variant<DifferenceDepthQueue *, TradeQueue *>;

        explicit QueuePoolDataSink(const DataSinkCfg &cfg):
            spotDepthQueue(Market::Spot, static_cast<int>(cfg.instruments.spot.size())),
            spotTradeQueue(Market::Spot, static_cast<int>(cfg.instruments.spot.size())),
            usdMFuturesDepthQueue(Market::UsdMFutures, static_cast<int>(cfg.instruments.usdMFutures.size())),
            usdMFuturesTradeQueue(Market::UsdMFutures, static_cast<int>(cfg.instruments.usdMFutures.size())),
            coinMFuturesDepthQueue(Market::CoinMFutures, static_cast<int>(cfg.instruments.coinMFutures.size())),
            coinMTradeQueue(Market::CoinMFutures, static_cast<int>(cfg.instruments.coinMFutures.size())) {
        }

        DifferenceDepthQueue spotDepthQueue;
        TradeQueue spotTradeQueue;
        DifferenceDepthQueue usdMFuturesDepthQueue;
        TradeQueue usdMFuturesTradeQueue;
        DifferenceDepthQueue coinMFuturesDepthQueue;
        TradeQueue coinMTradeQueue;

        std::map<std::pair<Market, StreamType>, Queue> queueLookup{
            {{Market::Spot, StreamType::DifferenceDepthStream}, &spotDepthQueue},
            {{Market::Spot, StreamType::TradeStream}, &spotTradeQueue},
            {{Market::UsdMFutures, StreamType::DifferenceDepthStream}, &usdMFuturesDepthQueue},
            {{Market::UsdMFutures, StreamType::TradeStream}, &usdMFuturesTradeQueue},
            {{Market::CoinMFutures, StreamType::DifferenceDepthStream}, &coinMFuturesDepthQueue},
            {{Market::CoinMFutures, StreamType::TradeStream}, &coinMTradeQueue}
        };

        Queue *getQueue(Market market, StreamType streamType) {
            const auto it = queueLookup.find({market, streamType});
            return it == queueLookup.end() ? nullptr : &it->second;
        }
};
