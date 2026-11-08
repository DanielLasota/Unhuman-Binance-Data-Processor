#pragma once

#include "core/SRB.hpp"
#include "enums/DataSinkCfg.hpp"
#include <map>


class SrbPool {
    public:
        explicit SrbPool(const DataSinkCfg &cfg) {
            for (auto market : cfg.instruments.getMarkets())
                for (auto streamType : cfg.instruments.getStreamTypes(market))
                    srbs.try_emplace(apSrbIdx(market, streamType), cfg.sCfg.srbCapacityBytes);
        }

        std::map<std::size_t, SRB> srbs;

        SRB &getSrb(Market market, StreamType streamType) {
            return srbs.at(apSrbIdx(market, streamType));
        }
};
