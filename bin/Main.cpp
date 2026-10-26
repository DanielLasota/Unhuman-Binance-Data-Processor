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
        const auto cfg = DataSinkCfg::fromFile("C:/Users/daniel/CLionProjects/Unhuman-Binance-Data-Processor/bin/Config.example.json");
        BinanceDataSink ds(cfg);
        ds.run();
        std::cout << "Collecting Binance data. Press Ctrl+C to stop.\n" << std::flush;
        while (ds.isRunning() && !stopRequested)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        ds.stop();
        std::cout << ds.status() << '\n';
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
