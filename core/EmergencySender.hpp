#pragma once

#include "core/DataWriter.hpp"
#include <atomic>


class EmergencySender {
    public:
        EmergencySender(const DataSinkCfg &cfg, const std::atomic<bool> &stopFlag, int retryIntervalSeconds = 3600);
        void run();

    private:
        void flushZipDirOnce();

        DataSinkCfg cfg;
        const std::atomic<bool> &stopFlag;
        DataWriter client;
        int retryIntervalSeconds;
};
