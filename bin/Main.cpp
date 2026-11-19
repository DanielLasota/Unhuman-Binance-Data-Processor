#include "data_sink/DataSinkFacade.hpp"
#include <chrono>
#include <csignal>
#include <iostream>
#include <thread>


volatile std::sig_atomic_t stopRequested = 0;

int main(const int argc, char *argv[]) {
    if (argc != 2) {
        std::cout << "Usage: " << argv[0] << " <config.json>\n";
        return 1;
    }

    std::signal(SIGINT, [](int) {
        stopRequested = 1;
    });
    std::signal(SIGTERM, [](int) {
        stopRequested = 1;
    });

    try { // TODO: check whether we can do wo it
        const auto cfg = DataSinkCfg::fromFile(argv[1]);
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
