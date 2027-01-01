import collections
import pathlib
import shutil
import struct
import subprocess
import sys


root = pathlib.Path(__file__).resolve().parents[2]
header = '#include "test/benchmark/StageProbe.hpp"\n'
slot = "4 * (key.first == Market::UsdMFutures) + 2 * (key.second == StreamType::DifferenceDepthStream) + cid"
setup = "StageProbe::consumer.prepare(); StageProbe::accepted.prepare(); StageProbe::polled.prepare();"


def instrument(destination):
    destination.mkdir(parents=True)
    files = subprocess.check_output([
        "git", "ls-files", "-z", "--", "CMakeLists.txt", "bin/Main.cpp", "dpdk.sh", "cmake",
        "cloud_storage_clients", "core", "data_sink", "enums", "test", "utils"
    ], cwd=root).decode().split("\0")
    for path in filter(None, files):
        target = destination / path
        target.parent.mkdir(exist_ok=True, parents=True)
        shutil.copy2(root / path, target)
    shutil.copy2(root / "test/benchmark/StageProbe.hpp", destination / "test/benchmark")

    def change(name, *edits):
        path = destination / name
        text = path.read_text()
        for marker, addition, before in edits:
            if text.count(marker) != 1:
                sys.exit(f"Check instrumentation point {marker} in {path}")
            text = text.replace(marker, addition + "\n" + marker if before else marker + "\n" + addition)
        path.write_text(header + text)

    change("core/Tcp.cpp",
           ("tcp.link.tx.publish();",
            "StageProbe::outgoing(packet->bytes.data(), packet->size, packet->ns);", True),
           ("if (tcp.buffered || lwip_stats.memp", "StageProbe::receive(tcp.tail, pcb->rcv_nxt);", True),
           ("lastRead = backlog->stamps[(start + bytes - 1) % TCP_WND];",
            "StageProbe::tcpNs = 0; StageProbe::lastStamp = lastRead;", False),
           ("tcp.lastRead = ns;",
            "StageProbe::tcpNs = StageProbe::arrivals[tcp.head % PBUF_POOL_SIZE]; StageProbe::lastStamp = ns;", False))
    change("core/Ws.cpp",
           ("const auto ts = tcp->timestamp();", "StageProbe::tlsNs = epochNs();", True),
           ("if (!sendFrame(10, payload))", "StageProbe::ping = ts;", True),
           ("if (!handler(payload, ts))", "StageProbe::payloadNs = epochNs();", True))
    change("core/SRB.hpp",
           ("storage.get().write.store(pos + total", "StageProbe::beforePublish = epochNs();", True))
    change("core/Client.cpp",
           ("Tcp tcp(link);", "StageProbe::begin(link.port & 7);", True),
           ("if (!link.messages++)", "StageProbe::published(ns, payload.size());", True))
    change("core/PacketLink.hpp", ("template <std::size_t required = 1> Packet *reserve() noexcept {",
           "std::uint32_t occupancy() const {return write.load() - read.load();}", True))
    change("core/Dpdk.cpp",
           ("bool Dpdk::start(const sCfg &cfg) {", setup, False),
           ("++tcpRx;", "StageProbe::polled.add({destination & 7u, ns, epochNs(), link->rx.occupancy()});", False),
           ("link.busySince = 0;",
            "if (frame->ns) StageProbe::accepted.add({link.port & 7u, frame->ns, epochNs(), link.tx.occupancy()});", True))
    change("core/QFeeder.cpp",
           ("const auto stamp = key.first", f"StageProbe::consumed({slot}, ts, msg, true);", True))
    change("core/Network.cpp", ("return response;",
           'std::cout << "HTTPS status=" << response.status << " local=" << ip << " bytes=" << response.body.size() << std::endl;',
           True))
    change("test/test/IngressFixture.hpp", ("IngressFixture(int clientCpu = 1) {", setup, False))
    change("test/benchmark/EndToEndBenchmark.cpp",
           ("while (ring.getNowait(payload, ns)) {",
            "StageProbe::consumed(depth ? 6 : 4, ns, payload, false);", False))
    print("Diagnostic build only. Run each trial in an empty working directory.")


def rows(directory, name):
    for path in sorted(directory.glob(f"probe-*-{name}.bin")):
        yield from struct.iter_unpack("<8Q", path.read_bytes())


def show(label, data):
    data.sort()
    n = len(data)
    if not n:
        return
    stats = []
    for p, name in [(5000, "50"), (9000, "90"), (9900, "99"), (9990, "99.9"), (9999, "99.99")]:
        if (10000 - p) * n >= 50000:
            stats.append("p" + name + "=" + str(data[(n * p + 9999) // 10000 - 1]))
    if n >= 500:
        stats.append("p99-p50=" + str(data[(n * 99 + 99) // 100 - 1] - data[(n - 1) // 2]))
    print(label, "n=" + str(n), "min=" + str(data[0]), *stats, "max=" + str(data[-1]))


def report(directory, warmup):
    polled = {}
    rxMax = 0
    for channel, ns, entry, depth, *_ in rows(directory, "polled"):
        index = (channel, ns)
        polled[index] = 0 if index in polled else entry
        rxMax = max(depth, rxMax)
    consumers = collections.defaultdict(collections.deque)
    for channel, ns, size, end, event, key, *_ in rows(directory, "consumer"):
        consumers[channel].append((ns, size, end, event, key))
    stats = collections.defaultdict(list)
    counts = collections.Counter()
    frames = sorted(rows(directory, "messages"), key=lambda row: row[7])
    if len(frames) <= warmup:
        sys.exit("No measured messages")
    haveConsumer = bool(consumers)
    for i, (channel, ns, size, tcp, tls, frame, before, after) in enumerate(frames):
        if haveConsumer:
            received, length, end, event, key = consumers[channel].popleft()
            if (received, length) != (ns, size):
                sys.exit("Message/consumer mismatch")
        if i < warmup:
            continue
        counts[channel] += 1
        entry = polled.get((channel, ns))
        if (tcp or not polled) and tcp <= tls <= frame <= before <= after:
            if tcp:
                stats["rx_to_tcp"].append(tcp - ns)
                stats["tcp_to_plaintext"].append(tls - tcp)
                if entry:
                    stats["rx_to_pmd_dispatch"].append(entry - ns)
                    stats["pmd_dispatch_to_tcp"].append(tcp - entry)
                    stats["pmd_dispatch_to_srb"].append(after - entry)
            stats["plaintext_to_frame"].append(frame - tls)
            stats["frame_to_srb"].append(after - frame)
        else:
            stats["staged_or_nonmonotonic"].append(after - ns)
        stats["publish_bracket"].append(after - before)
        stats["rx_to_srb"].append(after - ns)
        if haveConsumer:
            stats["srb_to_consumer_upper"].append(end - before)
            stats["rx_to_consumer"].append(end - ns)
            if entry:
                stats["pmd_dispatch_to_consumer"].append(end - entry)
            if event and event * (1000 if channel < 4 else 1000000) > 10**18:
                stats[f"lane{channel // 2}_rx_minus_E"].append(ns - event * (1000 if channel < 4 else 1000000))
    if any(consumers.values()):
        sys.exit("Unexpected consumer records")
    submitted = {}
    txMax = 0
    for channel, generated, at, depth, *_ in rows(directory, "accepted"):
        submitted[channel, generated] = at
        txMax = max(txMax, depth)
    excluded = 0
    for channel, generated, first, last, ping, *_ in rows(directory, "generated"):
        at = submitted.pop((channel, generated), None)
        if at is None:
            excluded += 1
            continue
        if warmup and generated < frames[warmup][1]:
            continue
        if first:
            stats["first_tcp_to_ack"].append(generated - first)
            stats["last_tcp_to_ack"].append(generated - last)
            stats["ack_to_pmd"].append(at - generated)
            stats["first_tcp_to_pmd"].append(at - first)
        if ping:
            stats["ping_rx_to_pmd"].append(at - ping)
    print("nanoseconds", "slots", dict(counts), "unsubmitted", excluded, "unmatched", len(submitted),
          "rx_before_dispatch_max", rxMax, "tx_before_release_max", txMax)
    for metric, values in stats.items():
        show(metric, values)
    if excluded or submitted:
        sys.exit("Unmatched transmissions")


if __name__ == "__main__":
    if len(sys.argv) < 3 or sys.argv[1] not in ("instrument", "report"):
        sys.exit("Usage: python3 StageProbe.py instrument NEW_DIR | report TRACE_DIR [warmup_messages]")
    folder = pathlib.Path(sys.argv[2]).resolve()
    if sys.argv[1] == "instrument":
        instrument(folder)
    else:
        report(folder, int(sys.argv[3]) if len(sys.argv) > 3 else 0)
