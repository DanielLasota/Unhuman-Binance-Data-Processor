#pragma once

#include "core/DataWriter.hpp"
#include <atomic>


class EmergencySender {
    public:
        EmergencySender(DataSinkCfg &cfg, std::atomic<bool> &stopFlag, int retryIntervalSeconds = 3600);
        void run();
        void stop() const;

    private:
        void flushZipDirOnce();

        DataSinkCfg cfg;
        std::atomic<bool> &stopFlag;
        DataWriter client;
        int retryIntervalSeconds;
};
