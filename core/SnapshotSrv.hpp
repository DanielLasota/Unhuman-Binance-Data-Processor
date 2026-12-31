#pragma once

#include "core/DataWriter.hpp"
#include "utils/Runtime.hpp"
#include "enums/AssetParams.hpp"
#include <atomic>


class SnapshotSrv {
    public:
        SnapshotSrv(const DataSinkCfg &cfg, const std::atomic<bool> &stopFlag);
        WorkerResult run();

    private:
        friend class PersistenceTest;
        DataSinkCfg cfg;
        const std::atomic<bool> &stopFlag;

        [[nodiscard]] std::expected<std::string, std::string>
        requestSnapshotWithTimestamps(const AssetParams &ap) const;
        [[nodiscard]] std::uint64_t calcNextSnapshotTime() const;
        WorkerResult fetchAndSaveSnapshots();
};
