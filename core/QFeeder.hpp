#pragma once

#include "utils/Runtime.hpp"

class QPool;
class SrbPool;
struct sCfg;


class QFeeder {
    public:
        QFeeder(QPool &qPool, SrbPool &srbPool, int cpu);

        WorkerResult run();

    private:
        QPool &qPool;
        SrbPool &srbPool;
        int cpu;
};
