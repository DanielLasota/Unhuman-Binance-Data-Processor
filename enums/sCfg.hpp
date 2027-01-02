#pragma once

#include <array>
#include <string>


struct sCfg {
        std::string savePath = "../dump/";
        bool showLogo = true;
        bool snapshots = true;
        int connTimeOutS{};
        int uploadRetryIntervalS{};
        int emergencyRetryIntervalS{};
        int downstreamCpu{};
        std::array<int, 6> cliCpus{};
        std::array<std::string, 6> cliIps{};
        std::string caFile;
        std::string wsNic;
        std::string snapshotNic;
        std::string bucketNic;
};
