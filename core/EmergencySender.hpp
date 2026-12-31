#pragma once

#include "utils/Runtime.hpp"

#include "core/DataWriter.hpp"
#include <atomic>


class EmergencySender {
    public:
        EmergencySender(const DataSinkCfg &cfg, const std::atomic<bool> &stopFlag, int retryIntervalSeconds = 3600);
        WorkerResult run();

    private:
        friend class PersistenceTest;
        WorkerResult flushZipDirOnce();

        DataSinkCfg cfg;
        const std::atomic<bool> &stopFlag;
        DataWriter client;
        int retryIntervalSeconds;
};
