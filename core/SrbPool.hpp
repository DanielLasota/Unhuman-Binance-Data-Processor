#pragma once

#include "core/SRB.hpp"
#include "enums/DataSinkCfg.hpp"
#include <map>


class SrbPool {
    public:
        explicit SrbPool(const DataSinkCfg &cfg) {
            for (const auto m : cfg.instruments.getMarkets())
                for (const auto st : cfg.instruments.getStreamTypes(m)) {
                    srbPool.try_emplace(2 * apSrbIdx(m, st), cfg.sCfg.srbCapacityBytes);
                    srbPool.try_emplace(2 * apSrbIdx(m, st) + 1, cfg.sCfg.srbCapacityBytes);
                }
        }

        std::map<std::size_t, SRB> srbPool;

        SRB &getSrb(const Market m, const StreamType st, const bool cid) {
            return srbPool.at(2 * apSrbIdx(m, st) + static_cast<std::size_t>(cid));
        }
};
