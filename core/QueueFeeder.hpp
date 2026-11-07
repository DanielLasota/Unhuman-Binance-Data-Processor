#pragma once

class QueuePool;
class SrbPool;
struct RuntimeCfg;


class QueueFeeder {
    public:
        QueueFeeder(QueuePool &queuePool, SrbPool &srbPool, const RuntimeCfg &runtimeCfg);

        void run();

    private:
        QueuePool &queuePool;
        SrbPool &srbPool;
        const RuntimeCfg &runtimeCfg;
};
