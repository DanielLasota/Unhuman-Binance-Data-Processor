#pragma once

#include "core/DataWriter.hpp"
#include "utils/Runtime.hpp"
#include "enums/AssetParams.hpp"
#include <atomic>
#include <functional>

class SnapshotSrv {
public:
    SnapshotSrv(
        const DataSinkCfg &cfg,
        std::atomic<bool> &stopFlag,
        std::function<void(std::string_view)> globalQueue = {}
    );
    void run();
    void stop();
    std::string requestSnapshotWithTimestamps(const AssetParams &ap);

private:
    std::uint64_t calcNextSnapshotTime() const;
    void fetchAndSaveSnapshots();
    DataSinkCfg cfg;
    std::atomic<bool> &stopFlag;
    std::function<void(std::string_view)> globalQueue;
};
