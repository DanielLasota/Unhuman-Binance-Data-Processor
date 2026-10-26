#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <memory>

class SpoolBudget;

struct RuntimeCfg {
    std::size_t slabCount = 128;
    std::size_t slabBytes = 256 * 1024;
    std::size_t largeSlabCount = 4;
    std::size_t maxMessageBytes = 4 * 1024 * 1024;
    std::size_t batchSize = 32;
    std::size_t drainBytes = 4 * 1024 * 1024;
    std::size_t archiveSegmentBytes = 64 * 1024 * 1024;
    std::size_t archiveSegmentRecords = 100000;
    std::size_t maxSpoolBytes = 4ULL * 1024 * 1024 * 1024;
    int overlapTimeoutSeconds = 120;
    int connectTimeoutSeconds = 15;
    int retryDelaySeconds = 5;
    int retryIntervalSeconds = 3600;
    bool pinThreads = true;
    bool snapshots = true;
    int downstreamCpu = 0;
    std::array<int, 6> ingressCpus{1, 2, 3, 4, 5, 6};
    std::array<std::string, 6> streamUrls{};
    std::array<std::string, 3> snapshotUrls{};
    std::string caFile;
    std::shared_ptr<SpoolBudget> spoolBudget;
};
