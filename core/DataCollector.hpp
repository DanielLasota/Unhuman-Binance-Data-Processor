#pragma once

#include "core/ArchiveSegmentStore.hpp"
#include "core/SharedRingBuffer.hpp"
#include "core/TradeQueue.hpp"
#include "core/DifferenceDepthQueue.hpp"
#include "core/QueueFlagsPool.hpp"
#include "utils/Runtime.hpp"
#include <array>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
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
    std::array<std::atomic<std::uint64_t>, 6> received{};
    std::array<std::atomic<std::uint64_t>, 6> receivedBytes{};

private:
    struct Lane {
        AssetParams ap;
        std::unique_ptr<TradeQueue> tq;
        std::unique_ptr<DifferenceDepthQueue> ddq;
        std::uint32_t overlapGeneration = 0;
        std::uint32_t minimumGeneration = 0;
    };
    struct ArchiveMessage {
        Market market;
        StreamType streamType;
        std::string pair;
        std::string msg;
        std::size_t bytes;
    };
    void archiveLoop();
    void process(
        std::size_t i,
        const Message &message
    );
    DataSinkCfg cfg;
    QueueFlagsPool &queueFlagsPool;
    std::atomic<bool> &stopFlag;
    Channels &channels;
    FailureState &failure;
    std::array<Lane, 6> lanes;
    std::deque<ArchiveMessage> archive;
    std::mutex archiveMutex;
    std::condition_variable archiveReady;
    bool collectorDone = false;
    std::atomic<bool> archiverDone{false};
    std::function<void(std::string_view)> observer;
};
