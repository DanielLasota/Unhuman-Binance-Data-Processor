#pragma once

#include "core/DepthQueue.hpp"
#include "core/TradeQueue.hpp"
#include "enums/DataSinkCfg.hpp"
#include <map>
#include <variant>


class QueuePool {
    public:
        using Queue = std::variant<DepthQueue, TradeQueue>;

        explicit QueuePool(const DataSinkCfg &cfg) {
            for (auto market : cfg.instruments.getMarkets()) {
                const auto pairsN = static_cast<int>(cfg.instruments.getPairs(market).size());
                for (auto streamType : cfg.instruments.getStreamTypes(market)) {
                    if (streamType == StreamType::DifferenceDepthStream)
                        queueLookup
                            .try_emplace(std::pair{market, streamType}, std::in_place_type<DepthQueue>, market, pairsN);
                    else
                        queueLookup
                            .try_emplace(std::pair{market, streamType}, std::in_place_type<TradeQueue>, market, pairsN);
                }
            }
        }

        std::map<std::pair<Market, StreamType>, Queue> queueLookup;

        Queue *getQueue(Market market, StreamType streamType) {
            const auto it = queueLookup.find({market, streamType});
            return it == queueLookup.end() ? nullptr : &it->second;
        }
};
