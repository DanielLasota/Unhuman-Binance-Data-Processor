#include "core/Client.hpp"
#include "core/URLFactory.hpp"
#include <simdjson.h>
#include <iostream>

Client::Client(const AssetParams &ap, const bool cid, SRB &clientToCollectorSrb, const RuntimeCfg &runtime):
    ap(ap),
    cid(cid),
    clientToCollectorSrb(clientToCollectorSrb),
    runtime(runtime) {
    auto &overrideUrl = runtime.streamUrls[apSrbIdx(ap.market, ap.streamType)];
    url = overrideUrl.empty() ? URLFactory::getStreamUrl(ap) : overrideUrl;
}

void Client::run() {
    if (!ws) {
        std::cout << toString(ap.market) << ' ' << toString(ap.streamType) << " Starting\n";
        ws = std::make_unique<WebSocket>(url, runtime.maxMsgBytes, runtime.caFile, runtime.connectTimeoutSeconds);
    }
}

void Client::close() {
    if (ws) {
        std::cout << toString(ap.market) << ' ' << toString(ap.streamType) << " Closing\n";
        ws->close();
    }
    ws.reset();
}

bool Client::poll() {
    if (!ws)
        throw std::logic_error("Client is not started");

    const bool progress = ws->poll([&](const std::string_view msg, const std::uint64_t ns) {
        // if (msg.find("\"stream\"") == std::string_view::npos) {
        //     thread_local simdjson::dom::parser parser;
        //     const auto document = parser.parse(msg.data(), msg.size()).value();
        //     simdjson::dom::element code;
        //     if (msg.find("serverShutdown") != std::string_view::npos || !document["code"].get(code))
        //         throw std::runtime_error("WebSocket server requested reconnect or rejected a request");
        //     return;
        // }
        if (!putNowait(msg, ns))
            throw BufferOverrun("Ingress byte ring exhausted; stream stopped with explicit gap");
    });

    if (ws->isClosed())
        throw std::runtime_error("WebSocket closed by peer");

    return progress;
}
