#include "core/Client.hpp"
#include "core/URLFactory.hpp"
#include "utils/TimeUtils.hpp"
#include <simdjson.h>
#include <chrono>
#include <format>
#include <iostream>


Client::Client(const AssetParams &ap, const bool cid, SRB &srb, const ::sCfg &sCfg):
    ap(ap),
    cid(cid),
    srb(srb),
    sCfg(sCfg),
    url(URLFactory::getStreamUrl(ap)) {
}

void Client::run() {
    thread = std::jthread([this](std::stop_token stop) {
        try {
            const auto idx = apSrbIdx(ap.market, ap.streamType);
            pinThread(sCfg.cliCpus[idx]);
            ws = std::make_unique<Ws>(url, sCfg.caFile, sCfg.connTimeOutS, sCfg.cliIps[idx], sCfg.wsNic);
            ws->onOpen = [this](std::string_view ip) {
                std::cout << std::format(
                    "{} Starting | {:<15} {:<23} | cid={} | ip={}\n",
                    getUtcIsoTs(),
                    toString(ap.market),
                    toString(ap.streamType),
                    static_cast<int>(cid),
                    ip
                );
            };
            ws->onClose = [this](const int code, const std::string_view reason) {
                std::cout << std::format(
                    "{} Closed   | {:<15} {:<23} | cid={} | code={} | reason={}\n",
                    getUtcIsoTs(),
                    toString(ap.market),
                    toString(ap.streamType),
                    static_cast<int>(cid),
                    code ? std::to_string(code) : "none",
                    jsonQuote(reason)
                );
            };
            while (!stop.stop_requested()) {
                poll();
                open.store(ws->isOpen(), std::memory_order_release); //remove
            }
        } catch (...) {
            failure.capture();
        }
        open.store(false, std::memory_order_release);
    });
}

bool Client::poll() {
    const bool progress = ws->poll([&](const std::string_view msg, const std::uint64_t ns) {
        if (!putNowait(msg, ns)) //make non throwable
            throw BufferOverrun("Ingress byte ring exhausted; stream stopped with explicit gap");
    });

    if (ws->isClosed())
        throw std::runtime_error("WebSocket closed by peer");

    return progress;
}

void Client::close() {
    thread.request_stop();
    if (thread.joinable())
        thread.join();
    const bool localClose = ws && ws->isOpen();
    if (ws && !ws->isClosed())
        ws->close();
    ws.reset();
    if (localClose)
        std::cout << std::format(
            "{} Closed   | {:<15} {:<23} | cid={:d} | local\n",
            getUtcIsoTs(),
            toString(ap.market),
            toString(ap.streamType),
            cid
        );
    failure.rethrow();
}
