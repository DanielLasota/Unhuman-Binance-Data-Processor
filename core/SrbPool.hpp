#pragma once

#include "core/SRB.hpp"
#include "enums/DataSinkCfg.hpp"
#include <algorithm>
#include <map>


class SrbPool {
    public:
        explicit SrbPool(const DataSinkCfg &cfg) {
            for (const auto m : cfg.instruments.getMarkets())
                for (const auto st : cfg.instruments.getStreamTypes(m)) {
                    srbPool.try_emplace(2 * apSrbIdx(m, st));
                    srbPool.try_emplace(2 * apSrbIdx(m, st) + 1);
                }
        }

        std::map<std::size_t, SRB> srbPool;

        bool ready() const noexcept {
            return std::ranges::all_of(srbPool, [](const auto &entry) {
                return entry.second.descriptor() >= 0;
            });
        }

        SRB &getSrb(const Market m, const StreamType st, const bool cid) {
            return srbPool.at(2 * apSrbIdx(m, st) + static_cast<std::size_t>(cid));
        }
};
