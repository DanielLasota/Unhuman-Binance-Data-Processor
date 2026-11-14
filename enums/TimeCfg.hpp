#pragma once

struct TimeCfg {
        int fileDurationSeconds = 60 * 3;
        int snapshotIntervalSeconds = 180;
        int wsLifetimeSeconds = 60 * 60 * 6;
};
