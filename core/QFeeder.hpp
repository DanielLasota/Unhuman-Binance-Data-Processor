#pragma once

#include "utils/Runtime.hpp"

class QPool;
class SrbPool;


class QFeeder {
    public:
        QFeeder(QPool &qPool, SrbPool &srbPool, int cpu, std::atomic<bool> &stopFlag);

        WorkerResult run();

    private:
        friend class QFeederTest;
        friend class RotationTest;

        QPool &qPool;
        SrbPool &srbPool;
        int cpu;
        std::atomic<bool> &stopFlag;
        std::size_t budget;
        bool draining{};

        bool waitForSpace(std::size_t admitted, std::size_t &limit);
};
