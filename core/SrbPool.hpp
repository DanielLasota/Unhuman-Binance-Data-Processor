#pragma once

#include "core/SRB.hpp"
#include "enums/RuntimeCfg.hpp"
#include <array>


class SrbPool {
    public:
        explicit SrbPool(const RuntimeCfg &cfg):
            spotDepthSrb(cfg.srbCapacityBytes, cfg.maxMsgBytes),
            spotTradeSrb(cfg.srbCapacityBytes, cfg.maxMsgBytes),
            usdMFuturesDepthSrb(cfg.srbCapacityBytes, cfg.maxMsgBytes),
            usdMFuturesTradeSrb(cfg.srbCapacityBytes, cfg.maxMsgBytes),
            coinMFuturesDepthSrb(cfg.srbCapacityBytes, cfg.maxMsgBytes),
            coinMFuturesTradeSrb(cfg.srbCapacityBytes, cfg.maxMsgBytes) {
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
