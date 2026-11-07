#pragma once

class QueuePool;
class SrbPool;
struct specsCfg;


class QueueFeeder {
    public:
        QueueFeeder(QueuePool &queuePool, SrbPool &srbPool, const specsCfg &sCfg);

        void run();

    private:
        QueuePool &queuePool;
        SrbPool &srbPool;
        const specsCfg &runtimeCfg;
};
