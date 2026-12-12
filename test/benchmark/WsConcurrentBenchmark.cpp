#include "WsBenchmark.hpp"
#include "core/WebSocket.hpp"


namespace {
Run measure(
    SSL_CTX *context,
    BIO *listener,
    const std::string &address,
    int serverCpu,
    const Batch &batch,
    Receiver receiver
) {
    return measure(
        context,
        listener,
        serverCpu,
        batch,
        receiver,
        [&](const auto &ciphertextBytes, auto measureReceive) {
            if (receiver != Receiver::WebSocket) {
                drainControl(address, batch.frames.size(), receiver, [&](auto drainBytes) {
                    measureReceive([&] {
                        drainBytes(ciphertextBytes);
                    });
                });
            } else {
                std::size_t count = 0;
                WebSocket ws("wss://" + address, wsCert, 15);
                const WebSocket::MessageHandler handler = [&](std::string_view, std::uint64_t) {
                    ++count;
                };
                auto poll = [&] {
                    return ws.poll(handler);
                };
                drain(count, batchMessages, poll);
                count = 0;
                measureReceive([&] {
                    drain(count, messages, poll);
                });
            }
        }
    );
}

void benchmark(
    SSL_CTX *context,
    BIO *listener,
    const std::string &address,
    const std::vector<int> &cpus,
    const char *file
) {
    const int serverCpu = cpus.front();
    const auto batch = loadBatch(file);
    double sendTime = 0, wsTime = 0, tlsTime = 0, rawTime = 0, prepareTime = 0;
    std::array<double, rounds> rates, senderTimes;
    std::vector<double> writeUs;
    constexpr std::array modes{Receiver::WebSocket, Receiver::Tls, Receiver::Tcp};
    std::array<std::uint64_t, 4> cycles{};
    std::array<int, 4> cycleSamples{};
    int faster = 0;
    for (int i = 0; i < rounds; ++i) {
        std::array<Run, modes.size()> runs;
        for (std::size_t j = 0; j < modes.size(); ++j) {
            const auto index = (i + j) % modes.size();
            runs[index] = measure(context, listener, address, serverCpu, batch, modes[index]);
        }
        const auto &[ws, tls, raw] = runs;
        if (ws.protocol != raw.protocol || ws.protocol != tls.protocol)
            fail("WS and controls negotiated different TLS parameters");
        const std::array samples{ws.clientCycles, tls.clientCycles, raw.clientCycles, ws.senderCycles};
        for (std::size_t j = 0; j < samples.size(); ++j) {
            cycles[j] += samples[j];
            cycleSamples[j] += samples[j] != 0;
        }
        if (i == 0)
            std::cout << '\n'
                      << file << " (" << ws.protocol << "), prepared TLS records " << ws.ciphertextBytes / 1048576.0
                      << " MiB\n";
        writeUs.insert(writeUs.end(), ws.writeUs.begin(), ws.writeUs.end());
        prepareTime += ws.prepareSeconds;
        tlsTime += tls.receiverSeconds;
        rates[i] = messages / ws.receiverSeconds / 1e6;
        wsTime += ws.receiverSeconds;
        senderTimes[i] = ws.senderSeconds;
        sendTime += ws.senderSeconds;
        rawTime += raw.receiverSeconds;
        faster += raw.receiverSeconds < ws.receiverSeconds;
    }
    std::ranges::sort(writeUs);
    const auto orderedRates = rates;
    std::ranges::sort(rates);
    const auto medianIndex = std::ranges::find(orderedRates, rates[rounds / 2]) - orderedRates.begin();
    const double millions = rounds * messages / 1e6;
    std::cout << std::fixed << std::setprecision(3) << "*WS avg                 " << millions / wsTime << " Mmsg/s\n"
              << "*WS elapsed / message   " << wsTime * 1000 / millions << " ns/msg\n"
              << "TLS-only avg           " << millions / tlsTime << " Mmsg/s\n"
              << "TLS-only elapsed / msg " << tlsTime * 1000 / millions << " ns/msg\n"
              << "WS min / median / max  " << rates.front() << " / " << rates[rounds / 2] << " / " << rates.back()
              << " Mmsg/s\n"
              << "Average payload        " << static_cast<double>(batch.payloadBytes) / batchMessages << " B\n"
              << "T1 last TCP write - T0 " << senderTimes[medianIndex] * 1000 << " ms (median WS run)\n"
              << "T2 last poll - T0      " << messages / (rates[rounds / 2] * 1000) << " ms (median WS run)\n"
              << "Sender elapsed/message " << sendTime * 1000 / millions << " ns/msg\n"
              << "TCP write samples      " << writeUs.size() << " batches\n"
              << "TCP write p50/p99/p99.9 " << writeUs[(writeUs.size() - 1) / 2] << " / "
              << writeUs[(writeUs.size() * 99 + 99) / 100 - 1] << " / "
              << writeUs[(writeUs.size() * 999 + 999) / 1000 - 1] << " us/batch\n"
              << "TLS preparation/run    " << prepareTime * 1000 / rounds << " ms (before T0)\n"
              << "WS payload throughput  "
              << rounds * batches * static_cast<double>(batch.payloadBytes) / wsTime / 1048576 << " MiB/s\n"
              << "Sender avg (TCP write) " << millions / sendTime << " Mmsg/s\n"
              << "Sender capacity (TCP drain) " << millions / rawTime << " Mmsg/s\n"
              << "Sender capacity / WS   " << wsTime / rawTime << "x, control faster in " << faster << '/' << rounds
              << " rounds\n";
    constexpr std::array labels{"WS client", "TLS-only client", "Raw TCP client", "WS sender"};
    for (std::size_t i = 0; i < labels.size(); ++i) {
        std::cout << labels[i] << " cycles/message  ";
        if (cycleSamples[i] == rounds)
            std::cout << static_cast<double>(cycles[i]) / (messages * rounds) << '\n';
        else
            std::cout << "unavailable\n";
    }
}
}

int main() {
    return runBenchmark("WsConcurrentBenchmark", benchmark);
}
