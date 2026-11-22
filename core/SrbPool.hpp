#pragma once

#include "core/SRB.hpp"
#include "enums/DataSinkCfg.hpp"
#include <map>


class SrbPool {
    public:
        explicit SrbPool(const DataSinkCfg &cfg) {
            for (auto market : cfg.instruments.getMarkets())
                for (auto streamType : cfg.instruments.getStreamTypes(market)) {
                    srbs.try_emplace(2 * apSrbIdx(market, streamType), cfg.sCfg.srbCapacityBytes);
                    srbs.try_emplace(2 * apSrbIdx(market, streamType) + 1, cfg.sCfg.srbCapacityBytes);
                }
        }

        std::map<std::size_t, SRB> srbs;

        SRB &getSrb(Market market, StreamType streamType, bool cid) {
            return srbs.at(2 * apSrbIdx(market, streamType) + static_cast<std::size_t>(cid));
        }
};
