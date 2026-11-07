#include "core/Client.hpp"
#include "core/URLFactory.hpp"
#include <simdjson.h>
#include <iostream>


Client::Client(const AssetParams &ap, const bool cid, SRB &srb, const ::sCfg &sCfg):
    ap(ap),
    cid(cid),
    srb(srb),
    sCfg(sCfg),
    url(URLFactory::getStreamUrl(ap)) {
}

void Client::run(std::mutex &mutex) {
    thread = std::jthread([this, &mutex](std::stop_token stop) {
        try {
            pinThread(sCfg.cliCpus[apSrbIdx(ap.market, ap.streamType)]);
            std::cout << toString(ap.market) << ' ' << toString(ap.streamType) << " Starting\n";
            ws = std::make_unique<WebSocket>(url, sCfg.caFile, sCfg.connTimeOutS);
            while (!stop.stop_requested()) {
                const bool progress = poll(mutex); //todo: wyjebac te wszystkie checki z hot pathu
                //todo: chyba bedzie trzeba wyjebac mutex, chyba bedzie trzeba zrobic tak, ze kazdy cli ma swoj srb.
                open.store(ws->isOpen(), std::memory_order_release);
                if (!progress)
                    std::this_thread::sleep_for(std::chrono::microseconds(100));
            }
        } catch (...) {
            failure.capture();
        }
        open.store(false, std::memory_order_release);
    });
}

void Client::close() {
    thread.request_stop();
    if (thread.joinable())
        thread.join();
    if (ws) {
        std::cout << toString(ap.market) << ' ' << toString(ap.streamType) << " Closing\n";
        ws->close();
    }
    ws.reset();
    failure.rethrow();
}

bool Client::poll(std::mutex &mutex) {
    const bool progress = ws->poll([&](const std::string_view msg, const std::uint64_t ns) {
        // if (msg.find("\"stream\"") == std::string_view::npos) {
        //     thread_local simdjson::dom::parser parser;
        //     const auto document = parser.parse(msg.data(), msg.size()).value();
        //     simdjson::dom::element code;
        //     if (msg.find("serverShutdown") != std::string_view::npos || !document["code"].get(code))
        //         throw std::runtime_error("WebSocket server requested reconnect or rejected a request");
        //     return;
        // }
        const std::lock_guard lock(mutex);
        if (!putNowait(msg, ns))
            throw BufferOverrun("Ingress byte ring exhausted; stream stopped with explicit gap");
    });

    if (ws->isClosed())
        throw std::runtime_error("WebSocket closed by peer");

    return progress;
}
