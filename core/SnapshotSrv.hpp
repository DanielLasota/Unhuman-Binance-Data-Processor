#pragma once

#include "core/DataWriter.hpp"
#include "utils/Runtime.hpp"
#include "enums/AssetParams.hpp"
#include <atomic>

class SnapshotSrv {
    public:
        SnapshotSrv(const DataSinkCfg &cfg, std::atomic<bool> &stopFlag);
        void run();
        void stop() const;

    private:
        [[nodiscard]] std::string requestSnapshotWithTimestamps(const AssetParams &ap) const;
        [[nodiscard]] std::uint64_t calcNextSnapshotTime() const;
        void fetchAndSaveSnapshots();
        DataSinkCfg cfg;
        std::atomic<bool> &stopFlag;
};
