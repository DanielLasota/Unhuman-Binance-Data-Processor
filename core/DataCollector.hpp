#pragma once

#include "core/ArchiveSegmentStore.hpp"
#include "core/TradeQueue.hpp"
#include "core/DifferenceDepthQueue.hpp"
#include "core/QueueFlagsPool.hpp"
#include "utils/Runtime.hpp"
#include <array>
#include <functional>
#include <thread>

using Channels = std::array<std::unique_ptr<SharedRingBuffer>, 6>;

class DataCollector {
public:
    DataCollector(
        const DataSinkCfg &cfg,
        QueueFlagsPool &queueFlagsPool,
        std::atomic<bool> &stopFlag,
        Channels &channels,
        FailureState &failure,
        std::function<void(std::string_view)> observer = {}
    );
    void run();
    std::atomic<std::uint64_t> accepted{0};

private:
    struct Lane {
        AssetParams ap;
        std::unique_ptr<TradeQueue> tq;
        std::unique_ptr<DifferenceDepthQueue> ddq;
        std::unique_ptr<SpscRingBuffer<BatchRef>> archive;
        std::unique_ptr<SpscRingBuffer<std::uint32_t>> completed;
        std::uint32_t overlapGeneration = 0;
        std::uint32_t minimumGeneration = 0;
    };
    void archiveLoop();
    void process(
        std::size_t i,
        BatchRef batch
    );
    DataSinkCfg cfg;
    QueueFlagsPool &queueFlagsPool;
    std::atomic<bool> &stopFlag;
    Channels &channels;
    FailureState &failure;
    std::array<Lane, 6> lanes;
    std::atomic<bool> collectorDone{false};
    std::atomic<bool> archiverDone{false};
    std::function<void(std::string_view)> observer;
};
