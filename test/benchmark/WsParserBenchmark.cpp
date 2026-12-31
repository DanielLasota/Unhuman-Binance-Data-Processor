#include "BenchmarkCpus.hpp"
#include "core/Ws.hpp"
#include "utils/Runtime.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cpuid.h>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>


namespace {
constexpr std::size_t uniqueMessages = 10'000;
constexpr std::size_t messages = 1'000'000;
constexpr std::size_t chunkBytes = 32'768;
constexpr int warmups = 3;
constexpr int rounds = 20;
static_assert(messages % uniqueMessages == 0);

void appendFrame(std::string &frames, std::string_view payload) {
    const std::uint64_t size = payload.size();
    frames += static_cast<char>(0x81);
    if (size < 126)
        frames += static_cast<char>(size);
    else {
        const int lengthBytes = size <= 65535 ? 2 : 8;
        frames += static_cast<char>(lengthBytes == 2 ? 126 : 127);
        for (int i = lengthBytes - 1; i >= 0; --i)
            frames += static_cast<char>((size >> (8 * i)) & 255);
    }
    frames += payload;
}

std::uint64_t threadCycles() {
    std::uint64_t value;
    static const int counter = [] {
        perf_event_attr event{};
        event.size = sizeof(event);
        event.type = PERF_TYPE_HARDWARE;
        event.config = PERF_COUNT_HW_CPU_CYCLES;
        event.pinned = 1;
        event.exclude_hv = 1;
        event.exclude_kernel = 1;
        return syscall(SYS_perf_event_open, &event, 0, -1, -1, PERF_FLAG_FD_CLOEXEC);
    }();
    if (counter >= 0 && read(counter, &value, sizeof(value)) == sizeof(value))
        return value;
    benchmarkFailure("Cannot read the parser thread's CPU cycle counter");
}

double median(std::array<double, rounds> values) {
    std::ranges::sort(values);
    return (values[(rounds - 1) / 2] + values[rounds / 2]) / 2;
}
}

void runWsParserBenchmark(const char *file) {
    std::ifstream input(std::filesystem::path(benchmarkDir) / file);
    std::vector<std::string> payloads(uniqueMessages);
    std::string batch;
    for (auto &payload : payloads) {
        std::uint64_t ts;
        if (!(input >> ts) || input.get() != '\t' || !std::getline(input, payload) || payload.empty())
            benchmarkFailure(std::string("Invalid or missing record in ") + file);
        appendFrame(batch, payload);
    }
    if (input.peek() != std::char_traits<char>::eof())
        benchmarkFailure(std::string("Unexpected extra record in ") + file);

    std::string frames;
    frames.reserve(batch.size() * (messages / uniqueMessages));
    for (std::size_t i = 0; i < messages / uniqueMessages; ++i)
        frames += batch;

    Ws socket;
    socket.state = Ws::State::Open;
    constexpr std::uint64_t timestamp = 1;
    const auto replay = [&](const Ws::MessageHandler &handler) {
        std::string_view remaining(frames);
        while (!remaining.empty()) {
            const auto chunk = remaining.substr(0, chunkBytes);
            if (!socket.parseFrames(chunk, handler, timestamp))
                benchmarkFailure("Rejected valid frame");
            while (socket.deferred)
                if (!socket.parseFrames({}, handler, timestamp))
                    benchmarkFailure("Rejected buffered frame");
            remaining.remove_prefix(chunk.size());
        }
    };

    std::size_t count = 0;
    replay([&](std::string_view payload, std::uint64_t ts) {
        if (count >= messages || payload != payloads[count % uniqueMessages] || ts != timestamp)
            benchmarkFailure("Payload or timestamp mismatch at message " + std::to_string(count));
        ++count;
        return true;
    });
    const auto check = [&] {
        if (count != messages || !socket.input.empty() || socket.fragmentedOpcode != 0)
            benchmarkFailure("Incomplete WebSocket replay");
    };
    check();
    const Ws::MessageHandler onMessage = [&](std::string_view, std::uint64_t) {
        ++count;
        return true;
    };
    for (int i = 0; i < warmups; ++i) {
        count = 0;
        replay(onMessage);
        check();
    }

    std::cout << file << " validated=" << messages << " frame_bytes=" << frames.size() << " warmups=" << warmups
              << "\nround Mmsg/s ns/msg cycles/msg\n"
              << std::flush;
    std::array<double, rounds> rates, nsPerMsg, cyclesPerMsg;
    using Clock = std::chrono::steady_clock;
    for (int i = 0; i < rounds; ++i) {
        count = 0;
        const auto first = threadCycles();
        const auto start = Clock::now();
        replay(onMessage);
        const auto end = Clock::now();
        const auto last = threadCycles();
        check();
        if (last <= first)
            benchmarkFailure("Parser thread cycle counter did not advance");
        nsPerMsg[i] = std::chrono::duration<double, std::nano>(end - start).count() / count;
        rates[i] = 1000 / nsPerMsg[i];
        cyclesPerMsg[i] = static_cast<double>(last - first) / count;
    }
    for (int i = 0; i < rounds; ++i)
        std::cout << i + 1 << ' ' << rates[i] << ' ' << nsPerMsg[i] << ' ' << cyclesPerMsg[i] << '\n';
    std::cout << "median " << median(rates) << ' ' << median(nsPerMsg) << ' ' << median(cyclesPerMsg) << std::endl;
}

int main() {
    const int cpu = benchmarkCpu("client_cpu");
    if (!pinThread(cpu))
        benchmarkFailure("Cannot pin benchmark thread");
    unsigned eax, ebx, ecx, edx;
    if (__get_cpuid(0x1a, &eax, &ebx, &ecx, &edx) && (eax >> 24) != 0 && (eax >> 24) != 0x40)
        benchmarkFailure("Select a performance core for client_cpu");
    std::cout << std::fixed << std::setprecision(3) << "CPU " << cpu << " chunk_bytes=" << chunkBytes << '\n';
    runWsParserBenchmark("UsdMFuturesTrade.tsv");
    runWsParserBenchmark("UsdMFuturesDepth.tsv");
}
