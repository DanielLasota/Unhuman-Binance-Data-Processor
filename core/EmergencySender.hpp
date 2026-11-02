#pragma once

#include "core/DataWriter.hpp"
#include <atomic>


class EmergencySender {
    public:
        EmergencySender(DataSinkCfg &cfg, std::atomic<bool> &stopFlag, int retryIntervalSeconds = 3600);
        void run();
        void stop();
        void flushZipDirOnce();

    private:
        DataSinkCfg cfg;
        std::atomic<bool> &stopFlag;
        DataWriter client;
        int retryIntervalSeconds;
};
