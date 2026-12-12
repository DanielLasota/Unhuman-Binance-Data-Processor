#include "BenchmarkCpus.hpp"
#include "CompilerInfo.hpp"
#include "core/SRB.hpp"
#include "utils/Runtime.hpp"
#include <algorithm>
#include <array>
#include <barrier>
#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <immintrin.h>
#include <iostream>
#include <thread>
#include <utility>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif


namespace {
using Clock = std::chrono::steady_clock;
using Records = std::vector<std::pair<std::uint64_t, std::string>>;
constexpr std::size_t uniqueMessages = 10'000;
constexpr std::size_t messagesPerRun = 1'000'000;
constexpr int warmups = 3;
constexpr int measuredRuns = 15;
constexpr int sampleStride = 7;
constexpr std::array ringSizesKiB{64, 256, 1024, 4096, 16384, 65536};
static_assert(messagesPerRun % uniqueMessages == 0);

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

std::uint64_t threadCycles() {
#ifdef _WIN32
    ULONG64 cycles;
    return QueryThreadCycleTime(GetCurrentThread(), &cycles) ? cycles : 0;
#else
    static const int counter = [] {
        perf_event_attr event{};
        event.size = sizeof(event);
        event.type = PERF_TYPE_HARDWARE;
        event.config = PERF_COUNT_HW_CPU_CYCLES;
        event.exclude_kernel = 1;
        event.exclude_hv = 1;
        event.pinned = 1;
        return static_cast<int>(syscall(SYS_perf_event_open, &event, 0, -1, -1, PERF_FLAG_FD_CLOEXEC));
    }();
    std::uint64_t cycles;
    return counter >= 0 && read(counter, &cycles, sizeof(cycles)) == sizeof(cycles) ? cycles : 0;
#endif
}

std::uint64_t timestampTicks() {
    _mm_lfence();
    const auto ticks = __rdtsc();
    _mm_lfence();
    return ticks;
}

double nanosecondsPerTick() {
    const auto start = Clock::now();
    const auto first = timestampTicks();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const auto last = timestampTicks();
    return std::chrono::duration<double, std::nano>(Clock::now() - start).count() / (last - first);
}

struct Run {
        double producerSeconds;
        double consumerSeconds;
        std::uint64_t failed;
};

Run measure(SRB &ring, std::string &msg, auto produce) {
    Clock::time_point t0, t2;
    std::barrier start(2, [&]() noexcept {
        t0 = Clock::now();
    });
    std::exception_ptr pinError;
    std::jthread consumer([&] {
        try {
            pinThread(benchmarkCpu("receiver_cpu"));
        } catch (...) {
            pinError = std::current_exception();
            start.arrive_and_drop();
            return;
        }
        start.arrive_and_wait();
        std::uint64_t rxTs;
        for (std::size_t consumed = 0; consumed < messagesPerRun;) {
            if (ring.getNowait(msg, rxTs))
                ++consumed;
        }
        t2 = Clock::now();
    });
    start.arrive_and_wait();
    if (pinError)
        std::rethrow_exception(pinError);
    const auto failed = produce();
    const auto t1 = Clock::now();
    consumer.join();
    return {std::chrono::duration<double>(t1 - t0).count(), std::chrono::duration<double>(t2 - t0).count(), failed};
}

struct PutLatency {
        double p50;
        double p99;
        double p999;
        double emptyProbeP50;
        std::size_t samples;
};

PutLatency measurePutLatency(SRB &ring, std::string &msg, const Records &records, double nsPerTick) {
    std::vector<std::uint64_t> latency;
    latency.reserve((messagesPerRun + sampleStride - 1) / sampleStride);
    measure(ring, msg, [&] {
        int untilSample = 0;
        std::uint64_t failed = 0;
        for (std::size_t i = 0; i < messagesPerRun / uniqueMessages; ++i) {
            for (const auto &[rxTs, payload] : records) {
                if (untilSample-- > 0) {
                    while (!ring.putNowait(payload, rxTs))
                        ++failed;
                    continue;
                }
                untilSample = sampleStride - 1;
                for (;;) {
                    const auto begin = timestampTicks();
                    const bool accepted = ring.putNowait(payload, rxTs);
                    const auto end = timestampTicks();
                    if (accepted) {
                        latency.push_back(end - begin);
                        break;
                    }
                    ++failed;
                }
            }
        }
        return failed;
    });
    std::ranges::sort(latency);
    auto percentileNs = [&](std::size_t perMille) {
        return latency[(latency.size() * perMille + 999) / 1000 - 1] * nsPerTick;
    };
    std::array<std::uint64_t, 1001> timerCost;
    for (auto &cost : timerCost) {
        const auto begin = timestampTicks();
        cost = timestampTicks() - begin;
    }
    std::ranges::sort(timerCost);
    return {
        percentileNs(500),
        percentileNs(990),
        percentileNs(999),
        timerCost[timerCost.size() / 2] * nsPerTick,
        latency.size()
    };
}

void row(const char *label, auto value, const char *unit = "") {
    std::cout << std::left << std::setw(34) << label << std::right << std::setw(12) << value << unit << '\n';
}

void printSummaryMetrics(const Run &median) {
    row("*1 msg mean put time", median.producerSeconds * 1e9 / messagesPerRun, " ns");
    row("*time per 1s", messagesPerRun / median.consumerSeconds / 1e6, " Milion/s");
    row("Failed put attempts", 100.0 * median.failed / (messagesPerRun + median.failed), "%");
}

Run benchmark(const char *stream, const Records &records, std::size_t ringBytes, double nsPerTick) {
    SRB ring(ringBytes);
    std::string msg;
    std::size_t payloadBytes = 0;
    for (const auto &[rxTs, payload] : records) {
        if (payload.size() > ringBytes - SRB::metaSize)
            throw std::runtime_error("Benchmark record exceeds ring capacity");
        payloadBytes += payload.size();
        if (payload.size() > msg.capacity())
            msg.reserve(payload.size());
    }

    auto publish = [&] {
        std::uint64_t failed = 0;
        for (std::size_t i = 0; i < messagesPerRun / uniqueMessages; ++i) {
            for (const auto &[rxTs, payload] : records) {
                while (!ring.putNowait(payload, rxTs))
                    ++failed;
            }
        }
        return failed;
    };
    for (int i = 0; i < warmups; ++i)
        measure(ring, msg, publish);
    std::array<Run, measuredRuns> runs;
    for (auto &run : runs)
        run = measure(ring, msg, publish);
    std::ranges::sort(runs, {}, &Run::consumerSeconds);
    const auto &median = runs[runs.size() / 2];

    std::uint64_t firstCycle, lastCycle;
    measure(ring, msg, [&] {
        firstCycle = threadCycles();
        const auto failed = publish();
        lastCycle = threadCycles();
        return failed;
    });

    const auto latency = measurePutLatency(ring, msg, records, nsPerTick);
    const double avgBytes = static_cast<double>(payloadBytes) / records.size();
    const double rate = messagesPerRun / median.consumerSeconds;
    std::cout << "\nSRB Concurrent - " << stream << " - Saturation\n" << std::fixed << std::setprecision(3);
    row("=====================================================================", "", "");
    printSummaryMetrics(median);
    row("Throughput", rate * avgBytes / 1048576.0, " MiB/s");
    row("Maximum sustained throughput (through 15 mln)", messagesPerRun / runs.front().consumerSeconds / 1e6, " M/s");
    row("Producer latency p99.9", latency.p999, " ns");
    row("Producer latency p99", latency.p99, " ns");
    row("Producer latency p50", latency.p50, " ns");
    row("Empty probe p50 (median)", latency.emptyProbeP50, " ns");
    row("Successful put samples", latency.samples);
    if (firstCycle && lastCycle > firstCycle)
        row("Producer cycles/put", static_cast<double>(lastCycle - firstCycle) / messagesPerRun);
    else
        row("Producer cycles/put", "unavailable");
    std::cout << '\n';
    row("Parameter", "Value");
    row("Producer CPU", benchmarkCpu("client_cpu"));
    row("Consumer CPU", benchmarkCpu("receiver_cpu"));
    if (ringBytes < 1024 * 1024)
        row("Ring capacity", ringBytes / 1024, " KiB");
    else
        row("Ring capacity", ringBytes / (1024 * 1024), " MiB");
    row("Unique messages", records.size());
    row("Messages per run", messagesPerRun);
    row("Warmup runs", warmups);
    row("Measured runs", measuredRuns);
    row("Average payload", avgBytes, " B");
    row("T0 start", 0, " ms");
    row("T1 last put - T0", median.producerSeconds * 1000, " ms");
    row("T2 last get - T0", median.consumerSeconds * 1000, " ms");
    row("=====================================================================", "", "");
    return median;
}
}

int main() try {
    pinThread(benchmarkCpu("client_cpu"));
    std::cout << "Compiler command (CMake, SrbConcurrentBenchmark.cpp):" << compilerCommand << '\n';
    const auto nsPerTick = nanosecondsPerTick();
    const auto trade = loadRecords("UsdMFuturesTrade.tsv");
    const auto depth = loadRecords("UsdMFuturesDepth.tsv");
    struct Result {
            const char *stream;
            int ringKiB;
            Run median;
    };
    std::vector<Result> results;
    for (const auto &[stream, records] : {std::pair{"Trade", &trade}, std::pair{"Depth", &depth}}) {
        for (const auto kib : ringSizesKiB)
            results.push_back({stream, kib, benchmark(stream, *records, kib * 1024, nsPerTick)});
    }

    std::cout << "\nSRB Concurrent - Summary\n";
    for (const auto &[stream, kib, median] : results) {
        std::cout << '\n' << stream << " - SRB " << (kib < 1024 ? kib : kib / 1024) << (kib < 1024 ? " KiB" : " MiB")
                  << '\n';
        printSummaryMetrics(median);
    }
} catch (const std::exception &error) {
    std::cerr << "SrbConcurrentBenchmark failed: " << error.what() << '\n';
    return 1;
}


/*
        Metryki wydajnościowe
        Pole	Znaczenie
        Producer elapsed / msg	Średni czas skutecznego dodania jednej wiadomości, uwzględniający retry i narzut pętli.
        SPSC throughput	Liczba milionów wiadomości na sekundę przetworzonych przez producenta i konsumenta.
        Failed put attempts	Procent wywołań putNowait(), które zwróciły false. Nie oznacza utraty wiadomości.
        Payload throughput	Ilość danych użytkowych przetwarzanych w ciągu sekundy [MiB/s].
        Maximum sustained throughput	Najwyższa przepustowość osiągnięta spośród 15 przebiegów.
        Producer latency p99.9	99,9% zmierzonych udanych wywołań putNowait() trwało nie dłużej niż ta wartość.
        Producer latency p99	99% zmierzonych udanych wywołań trwało nie dłużej niż ta wartość.
        Producer latency p50	Mediana czasu wykonania udanego putNowait().
        Empty probe p50	Mediana narzutu samego mechanizmu pomiaru czasu.
        Successful put samples	Liczba udanych wywołań wykorzystanych do obliczenia percentyli latencji.
        Producer cycles/put	Średnia liczba cykli CPU przypadająca na skutecznie dodaną wiadomość, uwzględniająca retry i narzut pętli.

        Parametry benchmarku
        Pole	Znaczenie
        Producer CPU	Identyfikator logicznego CPU producenta.
        Consumer CPU	Identyfikator logicznego CPU konsumenta.
        Ring capacity	Pojemność SRB w bajtach, wyrażona w KiB lub MiB.
        Unique messages	Liczba różnych rekordów źródłowych – 10 000.
        Messages per run	Liczba wiadomości przetwarzanych w jednym przebiegu – 1 mln.
        Warmup runs	Liczba przebiegów rozgrzewających – 3.
        Measured runs	Liczba mierzonych przebiegów przepustowości – 15.
        Average payload	Średni rozmiar wiadomości bez metadanych SRB [B].
        T0 start	Moment rozpoczęcia benchmarku.
        T1 last put − T0	Czas od startu do zakończenia pracy producenta.
        T2 last get − T0	Czas od startu do odebrania ostatniej wiadomości przez konsumenta.

        Istotne: percentyle latencji zawierają narzut zegara, ale nie uwzględniają nieudanych prób. Metryki Producer elapsed / msg oraz Producer cycles/put uwzględniają natomiast również retry.

        Ponadto T1, T2 i Failed put attempts pochodzą z przebiegu wybranego według mediany czasu konsumenta, a nie z niezależnych median poszczególnych metryk.
 */
