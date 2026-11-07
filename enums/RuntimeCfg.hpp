#pragma once

#include <array>
#include <string>


struct RuntimeCfg {
        std::string savePath = "../dump/";
        bool showLogo = true;
        bool snapshots = true;
        std::size_t srbCapacityBytes = 16 * 1024 * 1024;
        int wsOverlapS = 240;
        int connTimeOutS = 15;
        int uploadRetryIntervalS = 5;
        int emergencyRetryIntervalS = 3600;
        int downstreamCpu = 10;
        std::array<int, 6> clientsCpus{14, 0, 12, 6, 2, 4};
        std::string caFile;
};
