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

using Srbs = std::array<std::unique_ptr<SharedRingBuffer>, 6>;

class DataCollector {
public:
    DataCollector(
        const DataSinkCfg &cfg,
        QueueFlagsPool &queueFlagsPool,
        std::atomic<bool> &stopFlag,
        Srbs &srbs,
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
        bool switchingWs = false;
    };
    struct ArchiveMessage {
        Market market;
        StreamType streamType;
        std::string pair;
        std::string msg;
        std::size_t bytes;
    };
    void archiveLoop();
    void updateQueue(std::size_t i);
    void process(
        std::size_t i,
        const std::string &msg,
        std::uint64_t ts,
        bool cid
    );
    DataSinkCfg cfg;
    QueueFlagsPool &queueFlagsPool;
    std::atomic<bool> &stopFlag;
    Srbs &channels;
    FailureState &failure;
    std::array<Lane, 6> lanes;
    std::deque<ArchiveMessage> archive;
    std::mutex archiveMutex;
    std::condition_variable archiveReady;
    bool collectorDone = false;
    std::atomic<bool> archiverDone{false};
    std::function<void(std::string_view)> observer;
};
