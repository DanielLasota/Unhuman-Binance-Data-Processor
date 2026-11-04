#pragma once

#include <atomic>


struct DataSinkCfg;
class QueuePoolDataSink;

class DataCollector {
    public:
        DataCollector(const DataSinkCfg &cfg, QueuePoolDataSink &queuePool, const std::atomic<bool> &stopFlag);
        void run();

    private:
        const DataSinkCfg &cfg;
        QueuePoolDataSink &queuePool;
        const std::atomic<bool> &stopFlag;
};
