#pragma once

#include "core/DataWriter.hpp"
#include "utils/Runtime.hpp"
#include "enums/AssetParams.hpp"
#include <atomic>


class SnapshotSrv {
    public:
        SnapshotSrv(const DataSinkCfg &cfg, const std::atomic<bool> &stopFlag);
        void run();

    private:
        [[nodiscard]] std::string requestSnapshotWithTimestamps(const AssetParams &ap) const;
        [[nodiscard]] std::uint64_t calcNextSnapshotTime() const;
        void fetchAndSaveSnapshots();
        DataSinkCfg cfg;
        const std::atomic<bool> &stopFlag;
};
