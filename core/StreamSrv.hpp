#pragma once

#include "core/Client.hpp"
#include "core/DataCollector.hpp"
#include <mutex>
#include <thread>
#include <vector>

class StreamService {
public:
    StreamService(
        DataSinkCfg cfg,
        std::array<
            QueueFlags,
            6> &queueFlags,
        std::atomic<bool> &stopFlag,
        Srbs &srbs,
        FailureState &failure
    );
    void run();
    std::array<std::atomic<std::uint64_t>, 6> overruns{};

private:
    void streamLoop(
        const AssetParams &ap,
        QueueFlags &qFlags
    );
    DataSinkCfg cfg;
    std::array<QueueFlags, 6> &queueFlags;
    std::atomic<bool> &stopFlag;
    Srbs &srbs;
    FailureState &failure;
    std::mutex overlapLock;
    std::vector<std::thread> tasks;
};
