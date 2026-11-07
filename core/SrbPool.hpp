#pragma once

#include "core/SRB.hpp"
#include "enums/RuntimeCfg.hpp"
#include <array>


class SrbPool {
    public:
        explicit SrbPool(const RuntimeCfg &cfg):
            spotDepthSrb(cfg.srbCapacityBytes),
            spotTradeSrb(cfg.srbCapacityBytes),
            usdMFuturesDepthSrb(cfg.srbCapacityBytes),
            usdMFuturesTradeSrb(cfg.srbCapacityBytes),
            coinMFuturesDepthSrb(cfg.srbCapacityBytes),
            coinMFuturesTradeSrb(cfg.srbCapacityBytes) {
        }

        SRB spotDepthSrb;
        SRB spotTradeSrb;
        SRB usdMFuturesDepthSrb;
        SRB usdMFuturesTradeSrb;
        SRB coinMFuturesDepthSrb;
        SRB coinMFuturesTradeSrb;

        std::array<SRB *, 6> srbs{
            &spotTradeSrb,
            &usdMFuturesTradeSrb,
            &coinMFuturesTradeSrb,
            &spotDepthSrb,
            &usdMFuturesDepthSrb,
            &coinMFuturesDepthSrb
        };

        SRB &getSrb(const Market m, const StreamType st) const {
            return *srbs[apSrbIdx(m, st)];
        }
};
