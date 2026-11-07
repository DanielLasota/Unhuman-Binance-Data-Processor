#pragma once

#include "core/SRB.hpp"
#include "enums/specsCfg.hpp"
#include <array>


class SrbPool {
    public:
        explicit SrbPool(const specsCfg &sCfg):
            spotDepthSrb(sCfg.srbCapacityBytes),
            spotTradeSrb(sCfg.srbCapacityBytes),
            usdMFuturesDepthSrb(sCfg.srbCapacityBytes),
            usdMFuturesTradeSrb(sCfg.srbCapacityBytes),
            coinMFuturesDepthSrb(sCfg.srbCapacityBytes),
            coinMFuturesTradeSrb(sCfg.srbCapacityBytes) {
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
