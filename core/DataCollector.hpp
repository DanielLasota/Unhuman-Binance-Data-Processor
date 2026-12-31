#pragma once

#include "utils/Runtime.hpp"

#include <atomic>


struct DataSinkCfg;
class QPool;

class DataCollector {
    public:
        DataCollector(const DataSinkCfg &cfg, QPool &qPool, const std::atomic<bool> &stopFlag);
        WorkerResult run();

    private:
        const DataSinkCfg &cfg;
        QPool &qPool;
        const std::atomic<bool> &stopFlag;
};
