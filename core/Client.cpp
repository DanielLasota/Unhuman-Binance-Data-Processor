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
            pinThread(sCfg.cliCpus[apSrbIdx(ap.market, ap.streamType)]);

            ws = std::make_unique<Ws>(url, sCfg.caFile, sCfg.connTimeOutS);
            ws->onOpen = [this](std::string_view ip) {
                std::cout << std::format(
                    "Starting {} {} {} | cid={} | ip={}\n",
                    getUtcIsoTs(),
                    toString(ap.market),
                    toString(ap.streamType),
                    static_cast<int>(cid),
                    ip
                );
            };
            ws->onClose = [this](int code, std::string_view reason) {
                std::cout << std::format(
                    "{} {} {} cid={} Closed code={} reason={}\n",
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
                open.store(ws->isOpen(), std::memory_order_release);
            }
        } catch (...) {
            failure.capture();
        }
        open.store(false, std::memory_order_release);
    });
}

bool Client::poll() {
    const bool progress = ws->poll([&](const std::string_view msg, const std::uint64_t ns) {
        if (!putNowait(msg, ns))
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
    if (ws && !ws->isClosed()) {
        std::cout
        << getUtcIsoTs()
        << ' ' << toString(ap.market)
        << ' ' << toString(ap.streamType)
        << " cid=" << cid
        << " Closing\n";
        ws->close();
    }
    ws.reset();
    failure.rethrow();
}
