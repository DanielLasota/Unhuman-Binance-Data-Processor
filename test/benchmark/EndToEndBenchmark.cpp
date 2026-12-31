#include "test/test/IngressFixture.hpp"
#include "test/benchmark/BenchmarkCpus.hpp"
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <sys/ioctl.h>
#include <charconv>
#include <latch>
#include <iomanip>
#include <numeric>
#include <utility>


namespace {
int counter(int pid) {
    perf_event_attr event{};
    event.size = sizeof(event);
    event.type = PERF_TYPE_HARDWARE;
    event.config = PERF_COUNT_HW_CPU_CYCLES;
    event.disabled = 1;
    event.exclude_kernel = 1;
    event.exclude_hv = 1;
    return syscall(SYS_perf_event_open, &event, pid, -1, -1, PERF_FLAG_FD_CLOEXEC);
}

void percentiles(const char *label, std::vector<std::uint64_t> &samples) {
    std::ranges::sort(samples);
    const auto at = [&](std::uint64_t quantile) {
        return samples[(samples.size() * quantile + 9999) / 10000 - 1];
    };
    std::cout << label << " n=" << samples.size() << " p50=" << at(5000);
    for (const auto &[rank, name] : {std::pair{9000, "p90"}, {9900, "p99"}, {9990, "p999"}, {9999, "p9999"}})
        if (samples.size() * (10000 - rank) >= 50000)
            std::cout << ' ' << name << '=' << at(rank);
    std::cout << " max=" << samples.back();
    if (samples.size() >= 500)
        std::cout << " p99-p50=" << at(9900) - at(5000);
    std::cout << '\n';
}

struct Record {
        std::string bytes;
        std::size_t messages{};
};

class Replay : public IngressFixture {
    public:
        explicit Replay(int cpu):
            IngressFixture(cpu) {
        }

        void compare(const std::vector<std::string> &payloads, unsigned repeats, bool validate) {
            auto *memory = BIO_new(BIO_s_mem());
            check(memory, "TLS output");
            SSL_set0_wbio(tls.get(), memory);
            auto *socket = SSL_get_rbio(tls.get());
            std::vector<std::string> encrypted(repeats + 1);
            std::string frames;
            std::uint64_t bytes{};
            for (unsigned batch = 0; batch <= repeats; ++batch) {
                frames.clear();
                for (unsigned row = 0; row < payloads.size(); ++row)
                    frames += frame(payloads[(batch + row) % payloads.size()]);
                std::size_t length{};
                check(
                    SSL_write_ex(tls.get(), frames.data(), frames.size(), &length) && length == frames.size(),
                    "record preparation"
                );
                char *data{};
                const auto count = BIO_get_mem_data(memory, &data);
                check(count > 0, "no ciphertext");
                encrypted[batch].assign(data, count);
                if (batch)
                    bytes += count;
                check(BIO_reset(memory) == 1, "TLS memory BIO reset");
            }
            const auto total = repeats * payloads.size();
            const auto cpu = benchmarkCpu("receiver_cpu");
            std::latch ready(1);
            std::atomic<std::size_t> completed{};
            Clock::time_point finish;
            std::jthread receiver([&] {
                if (!pinThread(cpu))
                    benchmarkFailure("Cannot pin benchmark thread");
                std::string payload;
                std::uint64_t ns;
                ready.count_down();
                for (unsigned batch = 0; batch <= repeats; ++batch) {
                    for (unsigned row = 0; row < payloads.size(); ++row) {
                        while (!ring.getNowait(payload, ns)) {
                        }
                        if (validate || batch == 0)
                            check(payload == payloads[(batch + row) % payloads.size()] && ns, "replay mismatch");
                    }
                    if (batch == repeats)
                        finish = Clock::now();
                    completed.store(batch + 1, std::memory_order_release);
                }
            });
            ready.wait();
            Clock::time_point start;
            auto deadline = Clock::now() + 120s;
            auto step = [&] {
                pump();
                if ((++iterations & 4095) == 0)
                    check(client->status() == ClientStatus::Ok && Clock::now() < deadline, "delivery stalled");
            };
            for (unsigned batch = 0; batch <= repeats; ++batch) {
                if (batch == 1) {
                    while (!completed.load(std::memory_order_acquire))
                        step();
                    start = Clock::now();
                }
                std::string_view remaining = encrypted[batch];
                while (!remaining.empty()) {
                    int rc = BIO_write(socket, remaining.data(), remaining.size());
                    if (rc > 0)
                        remaining.remove_prefix(rc);
                    else
                        check(BIO_should_retry(socket), "TCP write");
                    step();
                }
            }
            while (completed.load(std::memory_order_acquire) != repeats + 1)
                step();
            receiver.join();
            check(BIO_up_ref(socket) == 1, "restore TLS output");
            SSL_set0_wbio(tls.get(), socket);
            check(
                stopClient() == ClientStatus::Ok && channel().messages == total + payloads.size() && ring.empty(),
                "accounting"
            );
            const auto seconds = std::chrono::duration<double>(finish - start).count();
            std::cout << "prepared " << SSL_get_version(tls.get()) << ' ' << SSL_get_cipher_name(tls.get())
                      << " validation=" << validate << " ciphertext=" << bytes << " messages=" << total
                      << " elapsed=" << seconds << " Mmsg/s=" << total / seconds / 1e6 << std::endl;
            disconnect();
        }

        void measure(std::string_view mode, bool depth, unsigned repeats, unsigned rate) {
            const bool immediate = mode == "immediate";
            cfg.immediateAck = immediate;
            const std::string name = depth ? "UsdMFuturesDepth.tsv" : "UsdMFuturesTrade.tsv";
            std::ifstream input(std::string(benchmarkDir) + '/' + name);
            std::vector<std::string> payloads;
            std::vector<Record> records;
            std::size_t totalBytes{};
            std::uint64_t ns;
            while (input >> ns) {
                std::string payload;
                check(input.get() == '\t' && std::getline(input, payload) && !payload.empty(), "invalid fixture");
                auto bytes = frame(payload);
                if (records.empty() || records.back().bytes.size() + bytes.size() > 16384)
                    records.emplace_back();
                auto &record = records.back();
                record.bytes += bytes;
                ++record.messages;
                totalBytes += payload.size();
                payloads.push_back(std::move(payload));
            }
            check(payloads.size() == 10000, "fixture size");
            start(Market::UsdMFutures, depth ? StreamType::DifferenceDepthStream : StreamType::TradeStream, false);
            if (mode == "compare" || mode == "validate") {
                std::cout << name << ' ';
                compare(payloads, repeats, mode == "validate");
                return;
            }
            const std::size_t total = payloads.size() * repeats;
            std::vector<std::uint64_t> latencies(total);
            std::vector<std::uint64_t> late(records.size() * repeats);
            std::vector<std::uint64_t> completion(rate ? total : 0);
            std::string payload;
            payload.reserve(SRB::capacity);
            const int cycles = counter(clientPid());
            const auto run = [&](unsigned count, bool timed) {
                std::size_t sent{}, received{}, index{};
                const auto target = count * payloads.size();
                rxPackets = rxBytes = ackPackets = 0;
                minimumWindow = 65535;
                const auto retransmissions = lwip_stats.mib2.tcpretranssegs;
                if (timed && cycles >= 0)
                    ioctl(cycles, PERF_EVENT_IOC_ENABLE, 0);
                const auto epoch = epochNs();
                const auto start = Clock::now();
                auto schedule = start;
                std::size_t loops{};
                while (received < target) {
                    if (sent < target && (!timed || !rate || Clock::now() >= schedule)) {
                        const auto &record = records[index % records.size()];
                        std::size_t bytes{};
                        if (complete(SSL_write_ex(tls.get(), record.bytes.data(), record.bytes.size(), &bytes))) {
                            check(bytes == record.bytes.size(), "partial record");
                            if (timed && rate)
                                late[index] =
                                    std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - schedule)
                                        .count();
                            ++index;
                            sent += record.messages;
                            if (timed && rate)
                                schedule = start + std::chrono::nanoseconds(sent * 1000000000ULL / rate);
                        }
                    }
                    pump();
                    while (ring.getNowait(payload, ns)) {
                        if (timed && received < target) {
                            const auto now = epochNs();
                            check(now >= ns, "virtual receive clock regression");
                            latencies[received] = now - ns;
                            if (rate)
                                completion[received] = now;
                        }
                        check(received < sent && payload == payloads[received % payloads.size()], "payload mismatch");
                        ++received;
                    }
                    if (!(++loops & 0xffff)) {
                        check(client->status() == ClientStatus::Ok, "client failed");
                        check(Clock::now() - start < 120s, "benchmark timeout");
                    }
                }
                const auto end = Clock::now();
                if (!timed)
                    return;
                std::uint64_t ticks{};
                if (cycles >= 0) {
                    ioctl(cycles, PERF_EVENT_IOC_DISABLE, 0);
                    if (read(cycles, &ticks, sizeof(ticks)) != sizeof(ticks))
                        ticks = 0;
                    close(cycles);
                }
                const double seconds = std::chrono::duration<double>(end - start).count();
                std::cout << std::fixed << std::setprecision(3) << name << " immediate=" << immediate
                          << " offered=" << rate << " seconds=" << seconds << " sent=" << sent
                          << " consumed=" << received << " Mmsg/s=" << received / seconds / 1e6
                          << " MiB/s=" << totalBytes * count / seconds / 1048576
                          << " Mpps=" << rxPackets / seconds / 1e6 << " packets=" << rxPackets << " bytes=" << rxBytes
                          << " acks=" << ackPackets << " retx=" << lwip_stats.mib2.tcpretranssegs - retransmissions
                          << " zero=" << sawZero << " minRwnd=" << (minimumWindow << TCP_RCV_SCALE)
                          << " cycles/msg=" << (ticks ? static_cast<double>(ticks) / received : -1)
                          << " cycles/packet=" << (ticks ? static_cast<double>(ticks) / rxPackets : -1) << '\n';
                percentiles("virtual_rx_to_consume_ns", latencies);
                check(sent == target && index == late.size(), "incomplete replay");
                if (rate) {
                    percentiles("sender_lag_ns", late);
                    std::size_t message = 0;
                    for (std::size_t i = 0; i < index; ++i) {
                        const auto due = epoch + message * 1000000000ULL / rate;
                        const auto size = records[i % records.size()].messages;
                        for (std::size_t j = 0; j < size; ++j) {
                            check(completion[message] >= due, "arrival schedule clock regression");
                            completion[message++] -= due;
                        }
                    }
                    check(message == target, "arrival count");
                    percentiles("scheduled_record_to_consume_ns", completion);
                }
            };
            run(1, false);
            run(repeats, true);
            check(stopClient() == ClientStatus::Ok, "client stop");
            const auto &stats = channel();
            std::cout << "messagesWithWarmup=" << stats.messages << " peakSrb=" << stats.highWater
                      << " txBusy=" << stats.txBusy << " maxTimerGapNs=" << stats.maxTimerGapNs << std::endl;
            check(stats.messages == total + payloads.size() && ring.empty(), "accounting");
            disconnect();
        }
};
}

int main(int argc, char **argv) {
    if (argc == 6 && std::string_view(argv[0]) == "UnhumanClient")
        return Client::worker(argv);
    const auto cpu = benchmarkCpu("client_cpu");
    if (!pinThread(benchmarkCpu("sender_cpu")))
        benchmarkFailure("Cannot pin benchmark thread");
    Replay test(cpu);
    const auto number = [](const char *input) {
        unsigned value{};
        const auto end = input + std::strlen(input);
        auto [ptr, error] = std::from_chars(input, end, value);
        check(error == std::errc{} && ptr == end, "invalid argument");
        return value;
    };
    const std::string_view mode = argc > 1 ? argv[1] : "adaptive";
    const std::string_view data = argc > 2 ? argv[2] : "trade";
    const unsigned count = argc > 3 ? number(argv[3]) : 20;
    check(
        (mode == "adaptive" || mode == "immediate" || mode == "compare" || mode == "validate") &&
            (data == "trade" || data == "depth") && count && count <= 1000 && argc <= 5,
        "benchmark options"
    );
    test.measure(mode, data == "depth", count, argc > 4 ? number(argv[4]) : 0);
}
