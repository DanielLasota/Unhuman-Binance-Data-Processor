#include "BenchmarkCpus.hpp"
#include "core/SRB.hpp"
#include "utils/Runtime.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <utility>
#include <vector>


namespace {
using Records = std::vector<std::pair<std::uint64_t, std::string>>;
constexpr std::size_t uniqueMessages = 10'000;
constexpr std::size_t messagesPerRun = 1'000'000;

Records loadRecords(const char *file) {
    std::ifstream input(std::filesystem::path(benchmarkDir) / file);
    Records records(uniqueMessages);
    for (auto &[rxTs, payload] : records) {
        if (!(input >> rxTs) || input.get() != '\t' || !std::getline(input, payload) || payload.empty())
            throw std::runtime_error(std::string("Invalid or missing benchmark record in ") + file);
    }
    if (input.peek() != std::char_traits<char>::eof())
        throw std::runtime_error(std::string("Extra benchmark record in ") + file);
    return records;
}

void benchmark(const char *stream, const Records &records, std::size_t capacityKiB) {
    SRB ring(capacityKiB * 1024);
    const auto batchLimit = capacityKiB * 1024 * 3 / 4;
    std::vector<std::size_t> batchSizes{0};
    std::size_t bytes = 0;
    for (std::size_t i = 0; i < messagesPerRun; ++i) {
        const auto size = SRB::metaSize + records[i % uniqueMessages].second.size();
        if (size > batchLimit)
            throw std::runtime_error("Record exceeds 75% of ring capacity");
        if (bytes + size > batchLimit) {
            batchSizes.push_back(0);
            bytes = 0;
        }
        ++batchSizes.back();
        bytes += size;
    }

    std::string msg;
    std::uint64_t ts;
    auto measurePutOnly = [&] {
        using Clock = std::chrono::steady_clock;
        Clock::duration elapsed{};
        auto record = records.begin();
        for (const auto count : batchSizes) {
            const auto start = Clock::now();
            for (std::size_t i = 0; i < count; ++i) {
                if (!ring.putNowait(record->second, record->first))
                    throw std::runtime_error("Unexpected full SRB");
                if (++record == records.end())
                    record = records.begin();
            }
            elapsed += Clock::now() - start;
            std::size_t drained = 0;
            while (ring.getNowait(msg, ts))
                ++drained;
            if (drained != count)
                throw std::runtime_error("Unexpected SRB drain count");
        }
        return std::chrono::duration<double>(elapsed).count();
    };

    for (int i = 0; i < 3; ++i)
        measurePutOnly();
    std::array<double, 15> runs;
    for (auto &seconds : runs)
        seconds = measurePutOnly();
    std::ranges::sort(runs);
    const auto seconds = runs[runs.size() / 2];
    auto row = [](const char *label, double value, const char *unit) {
        std::cout << std::left << std::setw(22) << label << std::right << std::setw(10) << value << unit << '\n';
    };
    std::cout << "\n" << stream << " - " << capacityKiB << " KiB\n" << std::fixed << std::setprecision(3);
    row("*time per 1s", messagesPerRun / seconds / 1e6, " Milion/s");
    row("*1 msg mean put time", seconds * 1e9 / messagesPerRun, " ns");
    row("Failed put attempts", 0.0, "%");
}
}

int main() try {
    pinThread(benchmarkCpu("client_cpu"));
    const auto trade = loadRecords("UsdMFuturesTrade.tsv");
    const auto depth = loadRecords("UsdMFuturesDepth.tsv");

    for (const auto size : {64, 256, 1024, 4096, 16384, 65536}) { benchmark("Depth", depth, size);}
    for (const auto size : {64, 256, 1024, 4096, 16384, 65536}) { benchmark("Trade", trade, size);}

} catch (const std::exception &error) {
    std::cerr << "SrbSimpleBenchmark failed: " << error.what() << '\n';
    return 1;
}
