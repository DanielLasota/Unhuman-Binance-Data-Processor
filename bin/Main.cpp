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

    std::cout << "Compiler: Intel oneAPI " << __INTEL_LLVM_COMPILER / 10000 << '.' << __INTEL_LLVM_COMPILER / 100 % 100
              << '.' << __INTEL_LLVM_COMPILER % 100 << '\n';
    std::cout << "Compilation: "
#ifdef __OPTIMIZE__
              << "optimized"
#else
              << "unoptimized"
#endif
#ifdef NDEBUG
              << " | assertions disabled"
#else
              << " | assertions enabled"
#endif
#if defined(_WIN32) && defined(_DEBUG)
              << " | debug CRT"
#elif defined(_WIN32)
              << " | release CRT"
#endif
              << '\n';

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
