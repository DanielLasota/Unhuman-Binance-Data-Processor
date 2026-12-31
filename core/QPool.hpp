#pragma once

#include "core/Continuity.hpp"
#include "core/DepthQueue.hpp"
#include "core/TradeQueue.hpp"
#include "enums/DataSinkCfg.hpp"
#include <map>
#include <variant>


class QPool {
    public:
        using Queue = std::variant<DepthQueue, TradeQueue>;

        explicit QPool(const DataSinkCfg &cfg) {
            for (auto m : cfg.instruments.getMarkets()) {
                const auto pairsN = static_cast<int>(cfg.instruments.getPairs(m).size());
                for (const auto &pair : cfg.instruments.getPairs(m))
                    continuity[m].try_emplace(pair);
                for (auto st : cfg.instruments.getStreamTypes(m)) {
                    if (st == StreamType::DifferenceDepthStream)
                        qLookup.try_emplace(std::pair{m, st}, std::in_place_type<DepthQueue>, m, pairsN);
                    else
                        qLookup.try_emplace(std::pair{m, st}, std::in_place_type<TradeQueue>, m);
                }
            }
        }

        std::map<std::pair<Market, StreamType>, Queue> qLookup;
        std::map<Market, std::map<std::string, Continuity, std::less<>>> continuity;

        alignas(64) std::atomic<std::size_t> released{};

        Queue *getQueue(Market m, StreamType st) {
            const auto it = qLookup.find({m, st});
            return it == qLookup.end() ? nullptr : &it->second;
        }
};
