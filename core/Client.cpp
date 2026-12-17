#include "core/Client.hpp"
#include "core/FlightRecorder.hpp"
#include "core/URLFactory.hpp"
#include "utils/TimeUtils.hpp"
#include <simdjson.h>
#include <chrono>
#include <iostream>
#include <utility>


Client::Client(const AssetParams &ap, const bool cid, SRB &srb, const ::sCfg &sCfg):
    ap(ap),
    cid(cid),
    lane(2 * apSrbIdx(ap.market, ap.streamType) + cid),
    srb(srb),
    sCfg(sCfg),
    url(URLFactory::getStreamUrl(ap)) {
}

std::string Client::connectionContext() const {
    return std::format(
        "{} {} cid={} Core={}",
        toString(ap.market),
        toString(ap.streamType),
        static_cast<int>(cid),
        sCfg.cliCpus[apSrbIdx(ap.market, ap.streamType)]
    );
}

void Client::reportFailure(const char *reason) const noexcept {
    try {
        const auto time = getUtcIsoTs();
        const auto context = connectionContext();
        const auto detail = std::format("{} {}{}", reason, ws ? ws->diagnostics() : "state=Starting", srb.sample());
        const bool sent = FlightRecorder::emit("failure", context, detail);
        std::cout << std::format("{} {} ERROR {} recorderSent={}\n", time, context, detail, sent);
    } catch (...) {
        FlightRecorder::emit("failure", {}, "diagnostics=unavailable");
        try {
            std::cout << getUtcIsoTs() << " Client ERROR " << reason << " diagnostics=unavailable\n";
        } catch (...) {
        }
    }
}

void Client::run(bool reconnect) {
    thread = std::jthread([this, reconnect](std::stop_token stop) {
        try {
            pinThread(sCfg.cliCpus[apSrbIdx(ap.market, ap.streamType)]);
            auto context = connectionContext();
            FlightRecorder::emit(reconnect ? "reconnecting" : "starting", context, std::format("lane={}", lane));
            std::cout << std::format("{} {} {}\n", getUtcIsoTs(), context, reconnect ? "Reconnecting" : "Starting");
            ws = std::make_unique<Ws>(url, sCfg.caFile, sCfg.connTimeOutS, std::move(context));
            while (!stop.stop_requested()) {
                poll();
                open.store(ws->isOpen(), std::memory_order_release);
            }
        } catch (const std::exception &error) {
            flushLatency();
            reportFailure(error.what());
            failure.capture();
        } catch (...) {
            flushLatency();
            reportFailure("Unknown client exception");
            failure.capture();
        }
        flushLatency();
        open.store(false, std::memory_order_release);
    });
}

void Client::flushLatency() noexcept {
    if (latency.messages) {
        FlightRecorder::sendSample(latency.packet(lane, false));
        latency = {};
    }
}

bool Client::poll() {
    const bool progress = ws->poll([&](const std::string_view msg, const std::uint64_t ns) {
        const bool first = FlightRecorder::active() &&
            (!latency.messages || latency.kernelNs / FlightRecorder::windowNs != ns / FlightRecorder::windowNs);
        const auto frameNs = first ? epochNs() : 0;
        if (!putNowait(msg, ns))
            throw BufferOverrun("Ingress byte ring exhausted " + srb.rejectionDetails(msg.size()));
        if (FlightRecorder::active()) {
            if (first) {
                flushLatency();
                latency.kernelNs = ns;
                latency.returnedNs = ws->recvReturnNs();
                latency.plaintextNs = ws->plaintextReadyNs();
                latency.frameNs = frameNs;
                latency.position = srb.publishedPosition();
            }
            if (latency.observe(msg, ap.market == Market::Spot, ns, ws->recvReturnNs(), ws->plaintextReadyNs()))
                FlightRecorder::sendSample(latency.packet(lane, true));
        }
    });

    if (ws->isClosed())
        throw std::runtime_error("WebSocket closed by peer");

    return progress;
}

void Client::close() {
    if (FlightRecorder::active()) {
        try {
            FlightRecorder::emit("stopRequested", connectionContext());
        } catch (...) {
        }
    }
    thread.request_stop();
    if (thread.joinable())
        thread.join();
    if (ws) {
        std::cout << std::format("{} {} Closing\n", getUtcIsoTs(), connectionContext());
        try {
            ws->close();
        } catch (const std::exception &error) {
            reportFailure(error.what());
            throw;
        }
    }
    ws.reset();
    failure.rethrow();
}
