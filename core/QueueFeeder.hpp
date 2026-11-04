#pragma once

class QueuePoolDataSink;
class SrbPool;
struct RuntimeCfg;


class QueueFeeder {
    public:
        QueueFeeder(QueuePoolDataSink &queuePool, SrbPool &srbPool, const RuntimeCfg &runtimeCfg);

        void run();

    private:
        QueuePoolDataSink &queuePool;
        SrbPool &srbPool;
        const RuntimeCfg &runtimeCfg;
};
