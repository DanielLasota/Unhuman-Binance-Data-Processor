#pragma once

#include "core/DataWriter.hpp"
#include "utils/Runtime.hpp"
#include "enums/AssetParams.hpp"
#include <atomic>
#include <map>


class QPool;

class SnapshotSrv {
    public:
        SnapshotSrv(const DataSinkCfg &cfg, const std::atomic<bool> &stopFlag, QPool &qPool);
        WorkerResult run();

    private:
        friend class PersistenceTest;
        DataSinkCfg cfg;
        const std::atomic<bool> &stopFlag;
        QPool &qPool;
        std::chrono::steady_clock::time_point nextRepair{};
        std::chrono::steady_clock::time_point retryAfter{};
        std::map<std::pair<Market, std::string>, std::string> lastFileNames;

        [[nodiscard]] std::expected<std::string, std::string>
        requestSnapshotWithTimestamps(const AssetParams &ap, std::uint64_t &id);
        [[nodiscard]] std::uint64_t calcNextSnapshotTime() const;
        WorkerResult fetchAndSaveSnapshots(bool scheduled);
};
