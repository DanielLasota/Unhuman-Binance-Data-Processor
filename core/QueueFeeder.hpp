#pragma once

class QueuePool;
class SrbPool;
struct sCfg;


class QueueFeeder {
    public:
        QueueFeeder(QueuePool &queuePool, SrbPool &srbPool, const sCfg &sCfg);

        void run();

    private:
        QueuePool &queuePool;
        SrbPool &srbPool;
        const sCfg &runtimeCfg;
};
