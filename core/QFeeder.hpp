#pragma once

class QPool;
class SrbPool;
struct sCfg;


class QFeeder {
    public:
        QFeeder(QPool &qPool, SrbPool &srbPool, int cpu);

        void run();

    private:
        QPool &qPool;
        SrbPool &srbPool;
        int cpu;
};
