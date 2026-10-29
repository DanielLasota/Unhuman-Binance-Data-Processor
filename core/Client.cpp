#include "core/Client.hpp"
#include "core/QueueFlagsPool.hpp"
#include "core/URLFactory.hpp"
#include "utils/Runtime.hpp"

Client::Client(
    const AssetParams &ap,
    bool cid,
    SharedRingBuffer &clientToCollectorSrb,
    std::uint32_t generation,
    const RuntimeCfg &runtime
)
    : ap(ap),
      cid(cid),
      generation(generation),
      clientToCollectorSrb(clientToCollectorSrb),
      runtime(runtime) {
    auto &overrideUrl = runtime.streamUrls[apChannelIdx(ap.market, ap.streamType)];
    url = overrideUrl.empty() ? URLFactory::getStreamUrl(ap) : overrideUrl;
}
void Client::run() {
    if (!ws) {
        logMessage(std::string(toString(ap.market)) + " " + std::string(toString(ap.streamType)) + " Starting", LogLevel::Info, "_stream_srv");
        ws = std::make_unique<WebSocket>(url, runtime.maxMessageBytes, runtime.caFile, runtime.connectTimeoutSeconds);
    }
}
void Client::close() {
    if (ws) {
        logMessage(std::string(toString(ap.market)) + " " + std::string(toString(ap.streamType)) + " Closing", LogLevel::Info, "_stream_srv");
        ws->close();
    }
    ws.reset();
}
bool Client::poll() {
    if (!ws)
        throw std::logic_error("Client is not started");
    bool progress = ws->poll([&](std::string_view msg, std::uint64_t ns) {
        if (!putNowait(msg, ns))
            throw BufferOverrun("Ingress byte ring exhausted; stream stopped with explicit gap");
    });
    if (ws->isClosed())
        throw std::runtime_error("WebSocket closed by peer");
    return progress;
}
void Client::updateSubscription(
    const std::string &action,
    const std::string &pair
) {
    auto method = action == "subscribe" ? "SUBSCRIBE" : action == "unsubscribe" ? "UNSUBSCRIBE" : "";
    if (std::string_view(method).empty())
        return;
    auto suffix = ap.streamType == StreamType::TradeStream ? "@trade" : "@depth@100ms";
    if (ws && ws->isOpen())
        ws->send("{\"method\":" + jsonQuote(method) + ",\"params\":[" + jsonQuote(pair + suffix) + "],\"id\":1}");
}
