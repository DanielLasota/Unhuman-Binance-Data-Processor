#pragma once

#include <array>
#include <string>
#include <memory>

class SpoolBudget;

struct RuntimeCfg {
        std::size_t srbCapacityBytes = 16 * 1024 * 1024;
        std::size_t maxMsgBytes = 4 * 1024 * 1024;
        std::size_t archiveSegmentBytes = 64 * 1024 * 1024;
        std::size_t archiveSegmentRecords = 100000;
        std::size_t maxSpoolBytes = 4ULL * 1024 * 1024 * 1024;
        int overlapTimeoutSeconds = 120;
        int connectTimeoutSeconds = 15;
        int retryDelaySeconds = 5;
        int retryIntervalSeconds = 3600;
        bool pinThreads = true;
        bool snapshots = true;
        int downstreamCpu = 10;
        std::array<int, 6> clientsCpus{14, 0, 12, 6, 2, 4};
        std::array<std::string, 6> streamUrls{};
        std::array<std::string, 3> snapshotUrls{};
        std::string caFile;
        std::shared_ptr<SpoolBudget> spoolBudget;
};
