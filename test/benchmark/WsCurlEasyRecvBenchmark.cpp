#include "WsBenchmark.hpp"


namespace {
void benchmark(
    SSL_CTX *context,
    BIO *listener,
    const std::string &address,
    const std::vector<int> &cpus,
    const char *file
) {
    const int serverCpu = cpus.front();
    const auto batch = loadBatch(file);
    double seconds = 0, controlSeconds = 0;
    std::array<double, rounds> rates;
    std::uint64_t cycles = 0;
    int cycleSamples = 0, faster = 0;
    std::uint64_t reads = 0, again = 0;
    for (int i = 0; i < rounds; ++i) {
        auto client = [&](const auto &, auto measureReceive) {
            auto curl = connectTls(address);
            std::array<char, 32 * 1024> buffer;
            auto receive = [&](std::size_t remaining, auto &successful, auto &retries) {
                while (remaining) {
                    std::size_t n;
                    const auto code = curl_easy_recv(curl.get(), buffer.data(), buffer.size(), &n);
                    if (code == CURLE_AGAIN) {
                        ++retries;
                        continue;
                    }
                    if (code != CURLE_OK || !n || n > remaining)
                        fail("Unexpected TLS read");
                    remaining -= n;
                    ++successful;
                }
            };
            std::uint64_t warmReads = 0, warmAgain = 0;
            receive(batch.frames.size(), warmReads, warmAgain);
            measureReceive([&] {
                receive(batch.frames.size() * batches, reads, again);
            });
        };
        auto control = [&](const auto &bytes, auto measureReceive) {
            drainControl(address, batch.frames.size(), Receiver::Tcp, [&](auto drainBytes) {
                measureReceive([&] {
                    drainBytes(bytes);
                });
            });
        };
        auto runControl = [&] {
            return measure(context, listener, serverCpu, batch, Receiver::Tcp, control);
        };
        Run tcp;
        if (i % 2 == 0)
            tcp = runControl();
        const auto tls = measure(context, listener, serverCpu, batch, Receiver::Tls, client);
        if (i % 2 != 0)
            tcp = runControl();
        if (tls.protocol != tcp.protocol || tls.ciphertextBytes != tcp.ciphertextBytes)
            fail("TLS and TCP control workloads differ");
        rates[i] = messages / tls.receiverSeconds / 1e6;
        seconds += tls.receiverSeconds;
        controlSeconds += tcp.receiverSeconds;
        faster += tcp.receiverSeconds < tls.receiverSeconds;
        cycles += tls.clientCycles;
        cycleSamples += tls.clientCycles != 0;
    }
    std::ranges::sort(rates);
    const double totalMessages = rounds * messages;
    std::cout << std::fixed << std::setprecision(3) << file << '\n'
              << seconds * 1e9 / (reads + again) << " ns/recv (receiver elapsed time / all recv attempts)\n"
              << seconds * 1e9 / totalMessages << " ns/msg\n"
              << totalMessages / seconds / 1e6 << " Mmsg/s\n"
              << batch.frames.size() * double(batches * rounds) / seconds / 1048576 << " MiB/s (frame bytes)\n"
              << reads << " successful reads, " << again << " CURLE_AGAIN (" << 100.0 * again / (reads + again)
              << "%)\n"
              << "Receiver min / median / max: " << rates.front() << " / " << rates[rounds / 2] << " / " << rates.back()
              << " Mmsg/s\n"
              << "TCP control: " << totalMessages / controlSeconds / 1e6 << " Mmsg/s, " << seconds / controlSeconds
              << "x receiver throughput, faster in " << faster << '/' << rounds << " pairs\n";
    std::cout << "Receiver cycles/msg: ";
    if (cycleSamples == rounds)
        std::cout << cycles / totalMessages << '\n';
    else
        std::cout << "unavailable\n";
}
}

int main() {
    return runBenchmark("WsCurlEasyRecvBenchmark", benchmark);
}
