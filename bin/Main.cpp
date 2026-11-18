#include "data_sink/DataSinkFacade.hpp"
#include <chrono>
#include <csignal>
#include <iostream>
#include <thread>


volatile std::sig_atomic_t stopRequested = 0;

int main() {
    std::signal(SIGINT, [](int) {
        stopRequested = 1;
    });
    std::signal(SIGTERM, [](int) {
        stopRequested = 1;
    });

    try {
        const DataSinkCfg cfg{
            .instruments =
                {
                    .usdMFutures =
                        {
                            .pairs = {"btcusdt"},
                            .streamTypes = {StreamType::TradeStream},
                        },
                },
            .time = {.fileDurationSeconds = 60, .snapshotIntervalSeconds = 180, .wsLifetimeSeconds = 1800},
            .saveTarget = SaveTargetEnum::Backblaze,
            .blobConnParams = {},
            .sCfg = {
                .savePath = "../dump/",
                .showLogo = true,
                .snapshots = false,
                .srbCapacityBytes = 16 * 1024 * 1024,
                .connTimeOutS = 15,
                .uploadRetryIntervalS = 5,
                .emergencyRetryIntervalS = 3600,
#ifdef _WIN32
                .downstreamCpu = 10,
                .cliCpus = {14, 0, 12, 6, 2, 4},
#else
                .downstreamCpu = 0,
                .cliCpus = {1, 3, 1, 3, 1, 3},
#endif
                .caFile = {}
            }
        };
        BinanceDataSink ds(cfg);
        ds.run();

        while (ds.isRunning() && !stopRequested)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        ds.stop();

    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
