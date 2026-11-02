#pragma once

#include "core/ArchiveSegmentStore.hpp"
#include "core/SrbPool.hpp"
#include "core/QueuePool.hpp"
#include "utils/Runtime.hpp"
#include <array>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>


class DataCollector {
    public:
        DataCollector(
            const DataSinkCfg &cfg,
            QueuePoolDataSink &queuePool,
            std::atomic<bool> &stopFlag,
            SrbPool &srbPool,
            FailureState &failure
        );
        void run();
        std::atomic<std::uint64_t> accepted{0};
        std::array<std::atomic<std::uint64_t>, 6> received{};
        std::array<std::atomic<std::uint64_t>, 6> receivedBytes{};

    private:
        //todo: rm ArhciveMessage. Unnscessary abstraction
        struct ArchiveMessage {
                Market m;
                StreamType st;
                std::string pair;
                std::string msg;
                std::size_t bytes;
        };
        void archiveLoop();
        void process(Market market, StreamType streamType, const std::string &msg, std::uint64_t ts, bool cid);
        DataSinkCfg cfg;
        std::atomic<bool> &stopFlag;
        SrbPool &srbPool;
        FailureState &failure;
        QueuePoolDataSink &queuePool;
        std::deque<ArchiveMessage> archive;
        std::mutex archiveMutex;
        std::condition_variable archiveReady;
        bool collectorDone = false;
        std::atomic<bool> archiverDone{false};
};
