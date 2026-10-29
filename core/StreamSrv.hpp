#pragma once

#include "core/Client.hpp"
#include "core/DataCollector.hpp"
#include <map>
#include <mutex>
#include <thread>
#include <vector>

class StreamService {
public:
    StreamService(
        const DataSinkCfg &cfg,
        QueueFlagsPool &queueFlagsPool,
        std::atomic<bool> &stopFlag,
        Channels &channels,
        FailureState &failure
    );
    void run();
    std::array<std::atomic<std::uint64_t>, 6> overruns{};
    void updateSubscriptions(
        const std::string &action,
        Market market,
        const std::string &pair
    );

private:
    struct Subscription {
        std::string action;
        std::string pair;
    };
    void streamLoop(AssetParams ap);
    DataSinkCfg cfg;
    QueueFlagsPool &queueFlagsPool;
    std::atomic<bool> &stopFlag;
    Channels &channels;
    FailureState &failure;
    std::mutex overlapLock;
    std::atomic<bool> isWsOverlapping{false};
    std::vector<std::thread> tasks;
    std::mutex subscriptionMutex;
    std::array<std::vector<Subscription>, 6> subscriptions;
};
