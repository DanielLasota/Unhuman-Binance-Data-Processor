#pragma once

#include <atomic>


struct DataSinkCfg;
class QPool;

class DataCollector {
    public:
        DataCollector(const DataSinkCfg &cfg, QPool &qPool, const std::atomic<bool> &stopFlag);
        void run();

    private:
        const DataSinkCfg &cfg;
        QPool &qPool;
        const std::atomic<bool> &stopFlag;
};
