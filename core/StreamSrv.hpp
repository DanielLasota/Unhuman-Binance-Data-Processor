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
        QueueFlagsPool &queueFlagsPool,
        std::atomic<bool> &stopFlag,
        Srbs &srbs,
        FailureState &failure
    );
    void run();
    std::array<std::atomic<std::uint64_t>, 6> overruns{};

private:
    void streamLoop(const AssetParams& ap);
    DataSinkCfg cfg;
    QueueFlagsPool &qfp;
    std::atomic<bool> &stopFlag;
    Srbs &srbs;
    FailureState &failure;
    std::mutex overlapLock;
    std::atomic<bool> isWsOverlapping{false};
    std::vector<std::thread> tasks;
};
