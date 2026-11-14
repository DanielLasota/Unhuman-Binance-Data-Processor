#pragma once

#include <atomic>


struct DataSinkCfg;
class QueuePool;

class DataCollector {
    public:
        DataCollector(const DataSinkCfg &cfg, QueuePool &queuePool, const std::atomic<bool> &stopFlag);
        void run();

    private:
        const DataSinkCfg &cfg;
        QueuePool &queuePool;
        const std::atomic<bool> &stopFlag;
};
