#include "WsBenchmark.hpp"
#include "core/Client.hpp"
#include <cmath>
#include <latch>
#include <sstream>
#include <limits>
#ifndef _WIN32
#include <pthread.h>
#endif
#include <optional>


class ClientBenchmark {
    public:
        static auto start(Client &client, const std::string &address) {
            client.url = "wss://" + address;
            client.run();
            return client.thread.native_handle();
        }
};

namespace {
constexpr std::size_t ringBytes = 64 * 1024 * 1024;
constexpr auto unavailable = std::numeric_limits<double>::quiet_NaN();
constexpr std::array threadNames{"Sender", "Client", "Consumer"};
constexpr std::array counterNames{"cycles/msg", "instructions/msg", "cache misses/msg", "branch misses/msg", "IPC"};

#ifdef _WIN32
using ThreadTarget = HANDLE;
ThreadTarget threadTarget(HANDLE thread, const char *) {
    return thread;
}
ThreadTarget currentTarget() {
    return GetCurrentThread();
}
#else
using ThreadTarget = pid_t;
ThreadTarget threadTarget(pthread_t thread, const char *name) {
    if (pthread_setname_np(thread, name) != 0)
        return -1;
    ThreadTarget found = -1;
    std::error_code error;
    for (const auto &entry : std::filesystem::directory_iterator("/proc/self/task", error)) {
        std::string comm;
        if (std::getline(std::ifstream(entry.path() / "comm"), comm) && comm == name) {
            if (found >= 0)
                return -1;
            found = static_cast<pid_t>(std::stoi(entry.path().filename().string()));
        }
    }
    return found;
}
ThreadTarget currentTarget() {
    return static_cast<pid_t>(syscall(SYS_gettid));
}
#endif

void verifyPlacement(std::jthread &sender, std::jthread::native_handle_type client, const std::vector<int> &cpus) {
#ifdef _WIN32
    PROCESSOR_NUMBER current{};
    GetCurrentProcessorNumberEx(&current);
    if (current.Number != cpus[2])
        fail("Consumer is running on an unexpected processor");
    const std::array<HANDLE, 3> threads{sender.native_handle(), client, GetCurrentThread()};
    for (std::size_t i = 0; i < threads.size(); ++i) {
        GROUP_AFFINITY affinity{};
        if (!GetThreadGroupAffinity(threads[i], &affinity) || affinity.Group != current.Group ||
            affinity.Mask != (KAFFINITY{1} << cpus[i]))
            fail("Thread affinity differs from the selected physical-core placement");
    }
#else
    if (sched_getcpu() != cpus[2])
        fail("Consumer is running on an unexpected processor");
    const std::array threads{sender.native_handle(), client, pthread_self()};
    for (std::size_t i = 0; i < threads.size(); ++i) {
        cpu_set_t affinity;
        if (pthread_getaffinity_np(threads[i], sizeof(affinity), &affinity) || CPU_COUNT(&affinity) != 1 ||
            !CPU_ISSET(cpus[i], &affinity))
            fail("Thread affinity differs from the selected physical-core placement");
    }
#endif
}

struct CounterValue {
        std::uint64_t value;
        std::uint64_t enabled;
        std::uint64_t running;
};
using Snapshot = std::array<std::optional<CounterValue>, 4>;

class ThreadCounters {
    public:
        explicit ThreadCounters(ThreadTarget target) {
#ifdef _WIN32
            thread = target;
#else
            fds.fill(-1);
            if (target < 0)
                return;
            constexpr std::array events{
                PERF_COUNT_HW_CPU_CYCLES,
                PERF_COUNT_HW_INSTRUCTIONS,
                PERF_COUNT_HW_CACHE_MISSES,
                PERF_COUNT_HW_BRANCH_MISSES
            };
            for (std::size_t i = 0; i < events.size(); ++i) {
                perf_event_attr attr{};
                attr.size = sizeof(attr);
                attr.type = PERF_TYPE_HARDWARE;
                attr.config = events[i];
                attr.exclude_kernel = 0;
                attr.exclude_hv = 1;
                attr.read_format = PERF_FORMAT_TOTAL_TIME_ENABLED | PERF_FORMAT_TOTAL_TIME_RUNNING;
                fds[i] = static_cast<int>(syscall(SYS_perf_event_open, &attr, target, -1, -1, PERF_FLAG_FD_CLOEXEC));
            }
#endif
        }

        ThreadCounters(const ThreadCounters &) = delete;
        ThreadCounters &operator=(const ThreadCounters &) = delete;

        ~ThreadCounters() {
#ifndef _WIN32
            for (int fd : fds)
                if (fd >= 0)
                    close(fd);
#endif
        }

        Snapshot sample() const {
            Snapshot snapshot{};
#ifdef _WIN32
            ULONG64 value;
            if (QueryThreadCycleTime(thread, &value))
                snapshot[0] = CounterValue{value, 0, 0};
#else
            for (std::size_t i = 0; i < fds.size(); ++i) {
                CounterValue value{};
                if (fds[i] >= 0 && read(fds[i], &value, sizeof(value)) == sizeof(value))
                    snapshot[i] = value;
            }
#endif
            return snapshot;
        }

    private:
#ifdef _WIN32
        HANDLE thread;
#else
        std::array<int, 4> fds;
#endif
};

struct Bounds {
        double lower = unavailable;
        double upper = unavailable;
};
using Metrics = std::array<Bounds, counterNames.size()>;

double perMessage(const std::optional<CounterValue> &first, const std::optional<CounterValue> &last) {
    if (!first || !last || last->value < first->value)
        return unavailable;
#ifndef _WIN32
    const auto running = last->running - first->running;
    if (!running || running != last->enabled - first->enabled)
        return unavailable;
#endif
    return static_cast<double>(last->value - first->value) / messages;
}

Metrics metrics(const Snapshot &before, const Snapshot &insideStart, const Snapshot &insideEnd, const Snapshot &after) {
    Metrics result{};
    for (std::size_t i = 0; i < before.size(); ++i) {
        const double inner = perMessage(insideStart[i], insideEnd[i]);
        const double outer = perMessage(before[i], after[i]);
        if (inner <= outer)
            result[i] = {inner, outer};
    }
    if (result[0].lower > 0)
        result[4] = {result[1].lower / result[0].upper, result[1].upper / result[0].lower};
    return result;
}

struct Fixture {
        std::vector<std::string> payloads;
        std::vector<std::size_t> offsets;
        Batch batch;

        explicit Fixture(const char *file):
            batch(loadBatch(file, [&](const std::string &payload, std::size_t offset) {
                payloads.push_back(payload);
                offsets.push_back(offset);
            })) {
        }
};

struct Replay {
        std::atomic<bool> start{false}, consumed{false}, closed{false};
        std::latch prepared{1};
        Clock::time_point t0, t1;
        std::uint64_t ciphertextBytes = 0;
        std::string protocol;
        const std::string endPayload;

        explicit Replay(const Fixture &fixture):
            endPayload(fixture.payloads.front() + '\n') {
        }

        std::jthread launch(SSL_CTX *context, BIO *listener, int cpu, const Fixture &fixture, Receiver mode) {
            return std::jthread([this, context, listener, cpu, &fixture, mode] {
                try {
                    pinThread(cpu);
                    auto tls = acceptServer(context, listener, mode);
                    auto *socket = SSL_get_rbio(tls.get());
                    protocol = std::string(SSL_get_version(tls.get())) + " " + SSL_get_cipher_name(tls.get());
                    const auto warmup = prepareRecord(tls.get(), fixture.batch.frames);
                    std::array<std::string, batches> records;
                    std::string frames;
                    for (std::size_t i = 0; i < records.size(); ++i) {
                        const auto offset = fixture.offsets[(i + 1) % batchMessages];
                        frames.assign(fixture.batch.frames, offset);
                        frames.append(fixture.batch.frames, 0, offset);
                        records[i] = prepareRecord(tls.get(), frames);
                        ciphertextBytes += records[i].size();
                    }
                    frames.clear();
                    appendFrame(frames, endPayload);
                    const auto end = prepareRecord(tls.get(), frames);
                    prepared.count_down();
                    sendRecords(socket, warmup);
                    while (!start.load(std::memory_order_acquire)) {
                    }
                    t0 = Clock::now();
                    for (const auto &record : records)
                        sendRecords(socket, record);
                    t1 = Clock::now();
                    consumed.wait(false);
                    if (mode == Receiver::WebSocket) {
                        sendRecords(socket, end);
                        closed.wait(false);
                    }
                } catch (const std::exception &error) {
                    fail(error.what());
                }
            });
        }

        void finishReceiving() {
            consumed.store(true);
            consumed.notify_one();
        }
};

struct Delivery {
        double sendMs;
        double elapsedMs;
        std::uint64_t ciphertextBytes;
        std::string protocol;
};

Delivery delivery(const Replay &replay, Clock::time_point received) {
    return {
        std::chrono::duration<double, std::milli>(replay.t1 - replay.t0).count(),
        std::chrono::duration<double, std::milli>(received - replay.t0).count(),
        replay.ciphertextBytes,
        replay.protocol
    };
}

struct Trial {
        Delivery pipeline, control;
};

struct Profile {
        Delivery pipeline;
        std::array<Metrics, 3> counters;
        double headUs, tailUs;
};

Delivery measureCapacity(
    SSL_CTX *context,
    BIO *listener,
    const std::string &address,
    const std::vector<int> &cpus,
    const Fixture &fixture
) {
    SRB ring(ringBytes);
    Replay replay(fixture);
    auto sender = replay.launch(context, listener, cpus[0], fixture, Receiver::Tcp);
    std::latch warmed(1);
    std::atomic<bool> drained{false};
    Clock::time_point received;
    std::jthread reader([&] {
        try {
            pinThread(cpus[1]);
            drainControl(address, fixture.batch.frames.size(), Receiver::Tcp, [&](auto drainBytes) {
                replay.prepared.wait();
                const auto ciphertextBytes = replay.ciphertextBytes;
                warmed.count_down();
                drainBytes(ciphertextBytes);
                received = Clock::now();
                drained.store(true, std::memory_order_release);
            });
        } catch (const std::exception &error) {
            fail(error.what());
        }
    });
    std::string payload;
    std::uint64_t ts;
    auto pollEmptyRing = [&] {
        if (ring.getNowait(payload, ts))
            fail("Unexpected record in TCP control ring");
    };
    while (!warmed.try_wait())
        pollEmptyRing();
    verifyPlacement(sender, reader.native_handle(), cpus);
    replay.start.store(true, std::memory_order_release);
    while (!drained.load(std::memory_order_acquire))
        pollEmptyRing();
    replay.finishReceiving();
    reader.join();
    sender.join();
    return delivery(replay, received);
}

enum class RunMode {
    Validate,
    Throughput,
    Profile
};

template <RunMode mode>
auto runTrial(
    SSL_CTX *context,
    BIO *listener,
    const std::string &address,
    const std::vector<int> &cpus,
    StreamType streamType,
    const Fixture &fixture
) {
    sCfg config;
    config.caFile = wsCert;
    config.cliCpus.fill(cpus[1]);
    config.connTimeOutS = 15;
    config.uploadRetryIntervalS = 1;
    config.emergencyRetryIntervalS = 1;
    config.srbCapacityBytes = ringBytes;
    config.downstreamCpu = cpus[2];
    SRB ring(config.srbCapacityBytes);
    Client client({Market::UsdMFutures, streamType, {"ethusdt"}, {}}, false, ring, config);
    std::ostringstream lifecycleMessages;
    struct RestoreOutput {
            std::streambuf *previous;
            ~RestoreOutput() {
                std::cout.rdbuf(previous);
            }
    } restore{std::cout.rdbuf(lifecycleMessages.rdbuf())};
    const auto clientThread = ClientBenchmark::start(client, address);
    Replay replay(fixture);
    auto sender = replay.launch(context, listener, cpus[0], fixture, Receiver::WebSocket);
    try {
        std::string payload;
        std::uint64_t ts;
        unsigned idle = 0;
        auto deadline = Clock::now() + std::chrono::seconds(120);
        auto receive = [&] {
            while (!ring.getNowait(payload, ts)) {
                if (++idle % 65536 == 0) {
                    client.rethrowIfFailed();
                    if (Clock::now() >= deadline)
                        fail("Timed out waiting for the expected SRB record");
                }
            }
        };
        for (std::size_t i = 0; i < batchMessages; ++i) {
            receive();
            if constexpr (mode == RunMode::Validate) {
                if (payload != fixture.payloads[i])
                    fail("Warmup payload or order mismatch");
            }
        }
        verifyPlacement(sender, clientThread, cpus);
        deadline = Clock::now() + std::chrono::seconds(120);
        Profile profile{};
        Clock::time_point t2, headEnd, tailStart;
        if constexpr (mode == RunMode::Profile) {
            const std::array<ThreadCounters, 3> counters{
                ThreadCounters(threadTarget(sender.native_handle(), "e2e-sender")),
                ThreadCounters(threadTarget(clientThread, "e2e-client")),
                ThreadCounters(currentTarget())
            };
            auto sample = [&] {
                return std::array{counters[0].sample(), counters[1].sample(), counters[2].sample()};
            };
            const auto before = sample();
            replay.start.store(true, std::memory_order_release);
            receive();
            const auto insideStart = sample();
            headEnd = Clock::now();
            for (std::size_t i = 1; i < messages - 1; ++i)
                receive();
            tailStart = Clock::now();
            const auto insideEnd = sample();
            receive();
            t2 = Clock::now();
            const auto after = sample();
            for (std::size_t i = 0; i < counters.size(); ++i)
                profile.counters[i] = metrics(before[i], insideStart[i], insideEnd[i], after[i]);
        } else {
            replay.start.store(true, std::memory_order_release);
            for (std::size_t i = 0; i < messages; ++i) {
                receive();
                if constexpr (mode == RunMode::Validate) {
                    const auto row = (i / batchMessages + 1 + i % batchMessages) % batchMessages;
                    if (payload != fixture.payloads[row])
                        fail("Measured-stream payload or order mismatch during validation");
                }
            }
            t2 = Clock::now();
        }
        replay.finishReceiving();
        receive();
        if (payload != replay.endPayload)
            fail("Extra SRB record before the end marker");
        client.close();
        if (!ring.empty())
            fail("Extra SRB record after the end marker");
        replay.closed.store(true);
        replay.closed.notify_one();
        sender.join();
        if constexpr (mode == RunMode::Profile) {
            profile.pipeline = delivery(replay, t2);
            profile.headUs = std::chrono::duration<double, std::micro>(headEnd - replay.t0).count();
            profile.tailUs = std::chrono::duration<double, std::micro>(t2 - tailStart).count();
            return profile;
        } else {
            return delivery(replay, t2);
        }
    } catch (const BufferOverrun &error) {
        std::cerr << "BufferOverrun: ";
        fail(error.what());
    } catch (const std::exception &error) {
        fail(error.what());
    }
}

void summary(const auto &trials, const std::string &name, auto project) {
    std::vector<double> values;
    for (const auto &trial : trials) {
        const double value = project(trial);
        if (std::isfinite(value))
            values.push_back(value);
    }
    std::cout << std::left << std::setw(44) << name << std::right;
    if (values.size() != trials.size()) {
        std::cout << "unavailable (" << values.size() << "/" << rounds << " samples)\n";
        return;
    }
    std::ranges::sort(values);
    std::cout << std::setw(12) << values.front() << std::setw(12) << values[rounds / 2] << std::setw(12)
              << values.back() << '\n';
}

void benchmark(
    SSL_CTX *context,
    BIO *listener,
    const std::string &address,
    const std::vector<int> &cpus,
    const char *file,
    bool details
) {
    const Fixture fixture(file);
    const auto type =
        std::string_view(file) == "UsdMFuturesTrade.tsv" ? StreamType::TradeStream : StreamType::DifferenceDepthStream;
    std::cout << "\n=== " << file << " ===\nSRB " << ringBytes / 1048576 << " MiB, starting full validation\n";
    const auto validated = runTrial<RunMode::Validate>(context, listener, address, cpus, type, fixture);
    std::cout << "Validated " << batchMessages + messages << " ordered payloads byte for byte, " << validated.protocol
              << ", measured ciphertext " << validated.ciphertextBytes << " bytes\n"
              << "Verified singleton CPU affinities: Sender " << cpus[0] << ", Client " << cpus[1]
              << ", Consumer running on " << cpus[2] << '\n';
    std::array<Trial, rounds> trials;
    const auto payloadMiB = static_cast<double>(fixture.batch.payloadBytes * batches) / 1048576;
    auto rate = [](const Trial &trial) {
        return messages / (trial.pipeline.elapsedMs * 1000);
    };
    auto capacity = [](const Trial &trial) {
        return messages / (trial.control.elapsedMs * 1000);
    };
    auto headroom = [](const Trial &trial) {
        return trial.pipeline.elapsedMs / trial.control.elapsedMs;
    };
    int faster = 0;
    std::cout << std::fixed << std::setprecision(3)
              << "\nRound   Send ms   *E2E ms   E2E Mmsg/s   TCP send ms   TCP drain ms   TCP Mmsg/s   TCP/E2E\n";
    for (std::size_t i = 0; i < trials.size(); ++i) {
        Delivery control;
        if (i % 2 == 0)
            control = measureCapacity(context, listener, address, cpus, fixture);
        auto &trial = trials[i];
        trial.pipeline = runTrial<RunMode::Throughput>(context, listener, address, cpus, type, fixture);
        if (i % 2 != 0)
            control = measureCapacity(context, listener, address, cpus, fixture);
        if (control.protocol != validated.protocol || trial.pipeline.protocol != validated.protocol ||
            control.ciphertextBytes != validated.ciphertextBytes ||
            trial.pipeline.ciphertextBytes != validated.ciphertextBytes)
            fail("TLS parameters or measured ciphertext size changed between replays");
        trial.control = control;
        faster += headroom(trial) > 1;
        std::cout << std::setw(5) << i + 1 << std::setw(10) << trial.pipeline.sendMs << std::setw(10)
                  << trial.pipeline.elapsedMs << std::setw(13) << rate(trial) << std::setw(14) << control.sendMs
                  << std::setw(15) << control.elapsedMs << std::setw(13) << capacity(trial) << std::setw(10)
                  << headroom(trial) << "x" << std::endl;
    }
    std::cout << "\n" << file << "  |  " << rounds << " completed trials\n";
    auto headings = [] {
        std::cout << std::left << std::setw(44) << "Metric" << std::right << std::setw(12) << "Min" << std::setw(12)
                  << "Median" << std::setw(12) << "Max" << '\n';
    };
    headings();
    summary(trials, "T1-T0 ms", [](const Trial &trial) {
        return trial.pipeline.sendMs;
    });
    summary(trials, "*T2-T0 ms (t of whole pipeline)", [](const Trial &trial) {
        return trial.pipeline.elapsedMs;
    });
    summary(trials, "*Mmsg/s", rate);
    summary(trials, "*ns/msg", [](const Trial &trial) {
        return trial.pipeline.elapsedMs * 1e6 / messages;
    });
    summary(trials, "payload MiB/s", [&](const Trial &trial) {
        return payloadMiB * 1000 / trial.pipeline.elapsedMs;
    });
    summary(trials, "Pipeline sender write Mmsg/s", [](const Trial &trial) {
        return messages / (trial.pipeline.sendMs * 1000);
    });
    summary(trials, "TCP control sender write Mmsg/s equivalent", [](const Trial &trial) {
        return messages / (trial.control.sendMs * 1000);
    });
    summary(trials, "TCP control completed Mmsg/s equivalent", capacity);
    summary(trials, "Paired TCP control / pipeline", headroom);
    std::cout << "TCP control faster in " << faster << "/" << rounds << " pairs\n";

    std::cout << "\nCPU profiling  |  " << rounds << " separate replays" << std::endl;
    std::array<Profile, rounds> profiles;
    for (auto &profile : profiles) {
        profile = runTrial<RunMode::Profile>(context, listener, address, cpus, type, fixture);
        if (profile.pipeline.protocol != validated.protocol ||
            profile.pipeline.ciphertextBytes != validated.ciphertextBytes)
            fail("CPU profiling replay differs from the validated workload");
    }
    headings();
    summary(profiles, "Counter start gap (us)", [](const Profile &trial) {
        return trial.headUs;
    });
    summary(profiles, "Counter end gap (us)", [](const Profile &trial) {
        return trial.tailUs;
    });
    std::cout << std::setprecision(5);
    if (details) {
        std::cout << "\nCPU counters per profiling run (lower..upper)\n";
        for (std::size_t i = 0; i < profiles.size(); ++i) {
            const auto &trial = profiles[i];
            std::cout << "Round " << std::setw(2) << i + 1 << "   Boundary gaps (us)  start " << trial.headUs
                      << "   end " << trial.tailUs << '\n';
            for (std::size_t j = 0; j < threadNames.size(); ++j) {
                for (std::size_t k = 0; k < counterNames.size(); ++k) {
                    const auto value = trial.counters[j][k];
                    if (std::isfinite(value.lower))
                        std::cout << "  " << std::left << std::setw(10) << threadNames[j] << std::setw(21)
                                  << counterNames[k] << std::right << value.lower << ".." << value.upper << '\n';
                }
            }
        }
    }
    std::cout << "\nCPU counter summary\n";
    headings();
    for (std::size_t j = 0; j < threadNames.size(); ++j) {
        for (std::size_t k = 0; k < counterNames.size(); ++k) {
            const auto name = std::string(threadNames[j]) + " " + counterNames[k];
            if (std::ranges::none_of(profiles, [&](const Profile &trial) {
                    return std::isfinite(trial.counters[j][k].lower);
                })) {
                std::cout << name << "  unavailable\n";
                continue;
            }
            summary(profiles, name + " lower", [&](const Profile &trial) {
                return trial.counters[j][k].lower;
            });
            summary(profiles, name + " upper", [&](const Profile &trial) {
                return trial.counters[j][k].upper;
            });
        }
    }
}
}

int main(int argc, char **argv) {
    const bool details = argc == 2 && std::string_view(argv[1]) == "--details";
    if (argc != 1 && !details) {
        std::cerr << "Usage: EndToEndBenchmark [--details]\n";
        return 1;
    }
    return runBenchmark(
        "EndToEndBenchmark",
        [details](auto *context, auto *listener, const auto &address, const auto &cpus, const char *file) {
            benchmark(context, listener, address, cpus, file, details);
        },
        3
    );
}
