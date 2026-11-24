#pragma once

#include "core/Client.hpp"
#include "core/QPool.hpp"
#include "core/SrbPool.hpp"
#include "enums/DataSinkCfg.hpp"
#include "utils/Runtime.hpp"
#include <mutex>


class StreamSrv {
    public:
        StreamSrv(
            DataSinkCfg cfg,
            QPool &qPool,
            std::atomic<bool> &stopFlag,
            SrbPool &srbPool,
            FailureState &failure
        );
        void run();

    private:
        template <class Queue> void streamLoop(const AssetParams &ap, Queue &q);
        DataSinkCfg cfg;
        QPool &qPool;
        std::atomic<bool> &stopFlag;
        SrbPool &srbPool;
        FailureState &failure;
        std::mutex overlapLock;
};
