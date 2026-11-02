#pragma once

#include "core/Client.hpp"
#include "core/QueuePool.hpp"
#include "core/SrbPool.hpp"
#include "enums/DataSinkCfg.hpp"
#include "utils/Runtime.hpp"
#include <mutex>
#include <thread>
#include <vector>


class StreamService {
    public:
        StreamService(
            DataSinkCfg cfg,
            QueuePoolDataSink &queuePool,
            std::atomic<bool> &stopFlag,
            SrbPool &srbPool,
            FailureState &failure
        );
        void run();
        std::array<std::atomic<std::uint64_t>, 6> overruns{};

    private:
        template <class Queue> void streamLoop(const AssetParams &ap, Queue &queue);
        DataSinkCfg cfg;
        QueuePoolDataSink &queuePool;
        std::atomic<bool> &stopFlag;
        SrbPool &srbPool;
        FailureState &failure;
        std::mutex overlapLock;
        std::vector<std::thread> tasks;
};
