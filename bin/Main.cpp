#include "data_sink/DataSinkFacade.hpp"
#include <charconv>
#include <csignal>
#include <iostream>
#include <thread>

namespace {
volatile std::sig_atomic_t interrupted = 0;
void onSignal(
  int
) {
  interrupted = 1;
}
}

int main(
  int argc,
  char **argv
) {
  try {
    std::string path;
    int runFor = 0;
    bool checkConfig = false;
    for (int i = 1; i < argc; ++i) {
      std::string_view arg(argv[i]);
      if (arg == "--config" && i + 1 < argc)
        path = argv[++i];
      else if (arg == "--run-for" && i + 1 < argc) {
        std::string_view value(argv[++i]);
        auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), runFor);
        if (error != std::errc{} || end != value.data() + value.size() || runFor <= 0)
          throw std::invalid_argument("--run-for requires positive seconds");
      } else if (arg == "--check-config")
        checkConfig = true;
      else if (arg == "--help") {
        std::cout << "Usage: UnhumanBinanceDataProcessor --config Config.json [--run-for SECONDS] [--check-config]\n";
        return 0;
      } else
        throw std::invalid_argument("Unknown or incomplete argument");
    }
    if (path.empty()) {
      std::cout << "Usage: UnhumanBinanceDataProcessor --config Config.json [--run-for SECONDS] [--check-config]\n";
      return argc == 1 ? 0 : 2;
    }
    // auto cfg = DataSinkCfg::fromFile(path);
    auto cfg = DataSinkCfg::fromFile("C:/Users/daniel/CLionProjects/Unhuman-Binance-Data-Processor/bin/Config.example.json");
    if (checkConfig) {
      std::cout << "Configuration valid\n";
      return 0;
    }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    BinanceDataSink sink(cfg);
    sink.run();
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(runFor);
    while (!interrupted && sink.isRunning() && (runFor == 0 || std::chrono::steady_clock::now() < deadline))
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    try {
      sink.stop();
    } catch (...) {
      std::cout << sink.status() << '\n';
      throw;
    }
    std::cout << sink.status() << '\n';
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "Error: " << error.what() << '\n';
    return 1;
  }
}
