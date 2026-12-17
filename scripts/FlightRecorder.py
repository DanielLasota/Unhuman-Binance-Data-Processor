import collections
import datetime
import json
import os
from pathlib import Path
import re
import selectors
import shutil
import signal
import socket
import struct
import subprocess
import sys
import time


second = 1_000_000_000
before = 300 * second
after = 60 * second
historyBudget = 48 * 1024 * 1024
maxReportBytes = 64 * 1024 * 1024


def utc():
    return datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="milliseconds").replace("+00:00", "Z")


def notice(text):
    print(f"{utc()} FlightRecorder {text}", flush=True)


def encode(row):
    return json.dumps(row, separators=(",", ":"), ensure_ascii=True).encode() + b"\n"


def fields(text):
    return dict(re.findall(r"(?:^| )(\w+)=([^\s]+)", text))


def classify(detail, evidence):
    data = fields(detail)
    observations = []
    if data.get("peerCloseCode", "-1") != "-1":
        observations.append("WebSocketCloseReceived")
    if data.get("localCloseRequested") == "true":
        observations.append("LocalCloseRequested")
    if data.get("tlsTracing") == "true" and data.get("tlsRxAlert", "-1") != "-1":
        alert = int(data["tlsRxAlert"])
        observations.append("TlsCloseNotifyReceived" if alert & 255 == 0 else "TlsAlertReceived")
    if data.get("tcpState") == "8":
        observations.append("TcpCloseWait")
    if "curlCode=0 EOF" in detail:
        observations.append("TransportEof")
    if "Ingress byte ring exhausted" in detail:
        observations.append("IngressExhausted")
    if "timestamp" in detail.lower():
        observations.append("TimestampFailure")
    if data.get("frameMissingPayloadBytes", "0") != "0":
        observations.append("IncompleteFrame")
    observations.extend(sorted(evidence))
    inference = "Unknown"
    if "IngressExhausted" in observations:
        inference = "LocalIngressLimit"
    elif "WebSocketCloseReceived" in observations:
        inference = "PeerWebSocketClose"
    elif "TlsCloseNotifyReceived" in observations:
        inference = "PeerTlsShutdown"
    elif "TcpResetAccepted" in evidence:
        inference = "InboundTcpReset"
    elif "TcpCloseWait" in observations or "TcpPassiveClose" in evidence:
        inference = "InboundTcpFin"
    elif "PacketResetRx" in evidence:
        inference = "InboundResetObserved"
    elif "PacketFinRx" in evidence:
        inference = "InboundFinObserved"
    return {"observed": observations, "inferred": inference, "rootCause": "Unknown"}


class History:
    def __init__(self, budget=historyBudget):
        self.rows = collections.deque()
        self.used = 0
        self.evicted = 0
        self.budget = budget

    def add(self, now, line):
        self.rows.append((now, line))
        self.used += len(line) + 160
        while self.rows and (self.rows[0][0] < now - before or self.used > self.budget):
            at, old = self.rows.popleft()
            if at >= now - before:
                self.evicted += 1
            self.used -= len(old) + 160


class Recorder:
    def __init__(self, directory):
        self.directory = directory
        self.history = History()
        self.sources = {"tcpdump": "disabled", "bpftrace": "disabled", "netlink": "unavailable"}
        self.streams = {}
        self.tids = {}
        self.lost = 0
        self.traceLost = 0
        self.report = None
        self.deadline = 0
        self.incidents = []
        self.skipped = 0
        self.sampleFailures = collections.Counter()
        self.previousHost = {}
        self.ingress = {}
        self.pid = os.getppid()
        self.previousEna = {}

    def quality(self):
        return dict(sources=self.sources.copy(), applicationDrops=self.lost, traceLossMessages=self.traceLost,
                    packetDrops="unknown", historyBudgetEvictions=self.history.evicted,
                    reportSkipped=self.skipped, sampleFailures=dict(self.sampleFailures))

    def writeFailure(self, error):
        report, self.report = self.report, None
        self.sampleFailures["report"] += 1
        notice(f"report write failed errno={error.errno} partial={report.name if report else 'unavailable'}")
        if report:
            try:
                report.close()
            except OSError:
                pass

    def append(self, line):
        if self.report.tell() + len(line) > maxReportBytes - 65536:
            self.skipped += 1
        else:
            self.report.write(line)

    def event(self, kind, **data):
        now = time.monotonic_ns()
        line = encode(dict(kind=kind, utc=utc(), receivedNs=now, **data))
        self.history.add(now, line)
        if self.report:
            try:
                self.append(line)
            except OSError as error:
                self.writeFailure(error)

    def start(self, now):
        self.directory.mkdir(mode=0o700, parents=True, exist_ok=True)
        name = f"ws-{time.time_ns()}-{os.getpid()}.jsonl"
        self.report = (self.directory / name).open("xb")
        self.skipped = 0
        self.deadline = now + after
        self.incidents.clear()
        first = self.history.rows[0][0] if self.history.rows else now
        self.append(encode(dict(kind="header", utc=utc(), schema=1, historySeconds=(now - first) / second,
                                quality=self.quality())))
        for _, line in self.history.rows:
            self.append(line)
        self.report.flush()
        notice(f"incident={self.report.name}")

    def finish(self, reason):
        if not self.report:
            return
        report, self.report = self.report, None
        with report:
            for incident in self.incidents:
                analysis = classify(incident["detail"], incident["evidence"])
                report.write(encode(dict(kind="summary", stream=incident["stream"], failureNs=incident["at"],
                                         recoveryMs=incident["recovery"], **analysis)))
                notice(f"stream={incident['stream']} inferred={analysis['inferred']} report={report.name}")
            report.write(encode(dict(kind="end", utc=utc(), reason=reason, quality=self.quality())))
        self.incidents.clear()

    def application(self, packet):
        stamp, lost, tid, event, stream, detail = packet.decode(errors="replace").split("\t", 5)
        at = int(stamp)
        self.lost = max(self.lost, int(lost))
        if event == "starting" or event == "reconnecting":
            self.tids[stream] = int(tid)
            self.streams.pop(stream, None)
        if event in ("transport", "connected"):
            self.streams[stream] = fields(detail)
        if event == "ingress":
            data = fields(detail)
            used = data.get("sampledUsedBytes", "")
            peak, consumed, lastChange = self.ingress.get(stream, (0, None, at))
            if used.isdecimal():
                peak = max(peak, int(used))
            if data.get("consumed") != consumed or used == "0":
                lastChange = at
            self.ingress[stream] = (peak, data.get("consumed"), lastChange)
            detail += f" peakSampledBytes={peak} unchangedReadMs={(at - lastChange) // 1000000}"
        self.event(event, atNs=at, stream=stream, tid=int(tid), detail=detail, lost=self.lost)
        if event == "failure":
            if not self.report:
                try:
                    self.start(time.monotonic_ns())
                except OSError as error:
                    self.writeFailure(error)
                    return
            if len(self.incidents) < 64:
                cookie = fields(detail).get("socketCookie")
                entry = dict(stream=stream, at=at, cookie=cookie, detail=detail, evidence=set(), recovery={})
                for observed, line in reversed(self.history.rows):
                    if observed < at - 5 * second:
                        break
                    if b'"kind":"kernel"' in line:
                        self.correlate(entry, json.loads(line))
                self.incidents.append(entry)
            else:
                self.skipped += 1
            try:
                self.report.flush()
            except OSError as error:
                self.writeFailure(error)
        elif event in ("detected", "reconnecting", "connected"):
            for incident in reversed(self.incidents):
                if incident["stream"] == stream and at >= incident["at"]:
                    incident["recovery"].setdefault(event, round((at - incident["at"]) / 1e6, 3))
                    break
        if event == "stopRequested":
            self.tids.pop(stream, None)

    @staticmethod
    def correlate(incident, event):
        cookie = incident["cookie"]
        if not cookie or not cookie.isdecimal() or event["cookie"] != cookie:
            return
        if incident["at"] - 5 * second <= event["atNs"] <= incident["at"]:
            incident["evidence"].add(event["action"])

    def kernel(self, stream, action, at, **extra):
        data = dict(stream=stream, cookie=self.streams[stream].get("socketCookie"), action=action, atNs=at, **extra)
        self.event("kernel", **data)
        for incident in self.incidents:
            self.correlate(incident, data)

    def failed(self, name, error):
        self.sampleFailures[name] += 1
        if self.sampleFailures[name] == 1:
            notice(f"source={name} error={type(error).__name__}")
        self.event("unavailable", source=name, error=type(error).__name__)

    def runSample(self, name, operation):
        try:
            self.event(name, values=operation())
        except (OSError, ValueError, IndexError, subprocess.SubprocessError) as error:
            self.failed(name, error)

    def ena(self):
        counts = enaCounters()
        delta = {}
        for device, stats in counts.items():
            previous = self.previousEna.get(device, {})
            delta[device] = {k: v - previous[k] for k, v in stats.items() if k in previous and previous[k] != v}
        self.previousEna = counts
        return dict(counters=counts, changedBy=delta)

    def host(self):
        counts = hostCounters()
        delta = {k: v - self.previousHost[k] for k, v in counts.items()
                 if isinstance(v, int) and k in self.previousHost and v != self.previousHost[k]}
        self.previousHost = counts
        sched = {}
        for name, tid in self.tids.items():
            try:
                running, waiting, slices = read(f"/proc/{self.pid}/task/{tid}/schedstat")[0].split()[:3]
                sched[name] = dict(runtimeNs=int(running), runQueueNs=int(waiting), slices=int(slices))
            except OSError:
                continue
        return dict(counters=counts, changedBy=delta, receivers=sched)


def read(path):
    return Path(path).read_text().splitlines()


def hostCounters():
    counters = {}
    for path in ("/proc/net/snmp", "/proc/net/netstat"):
        lines = read(path)
        for header, values in zip(lines[::2], lines[1::2]):
            group, *names = header.split()
            for key, value in zip(names, values.split()[1:]):
                if re.search("Retrans|Drop|Timeout|Abort|Rsts|Resets|Errors|Discards|NoRoutes|Overflow|MemoryPressures", key):
                    counters[group + key] = int(value)
    for line in read("/proc/net/dev")[2:]:
        device, numbers = line.split(":", 1)
        if device.strip() != "lo":
            counters[device.strip()] = list(map(int, numbers.split()))
    counters["softnet"] = [[int(v, 16) for v in line.split()[:3]] for line in read("/proc/net/softnet_stat")]
    counters["softIrq"] = [s.strip() for s in read("/proc/softirqs") if "NET_" in s]
    counters["irq"] = [s.strip() for s in read("/proc/interrupts") if "Tx-Rx" in s or "ena-" in s]
    counters["cpu"] = [s for s in read("/proc/stat") if s.startswith("cpu")]
    for resource in ("cpu", "memory"):
        path = Path("/proc/pressure") / resource
        if path.exists():
            counters[resource + "Pressure"] = read(path)
    return counters


def command(*args):
    return subprocess.check_output(args, timeout=1, text=True, stderr=subprocess.DEVNULL).splitlines()


def enaCounters():
    results = {}
    for device in Path("/sys/class/net").iterdir():
        if not (device / "device").exists():
            continue
        lines = command("ethtool", "-S", device.name)
        results[device.name] = {k.strip(): int(v) for k, sep, v in (s.partition(":") for s in lines)
                                if sep and v.strip().isdigit() and re.search(
                                    "allowance|reset|timeout|miss|fail|drop|empty_rx|error|_err|starvation|interface_", k)}
    return results


def tcpSamples(streams):
    cookies = {int(s["socketCookie"]): name for name, s in streams.items() if s.get("socketCookie", "").isdigit()}
    if not cookies:
        return {}
    result = {}
    for line in command("ss", "-HntieO"):
        match = re.search(r"\bsk:([a-fA-F0-9]+)\b", line)
        if match:
            cookie = int(match[1], 16)
            if cookie in cookies:
                result[cookies[cookie]] = {"socketCookie": cookie, "tcp": line.strip()[:2048]}
    return result


def traceProgram(pid):
    return r"""
BEGIN { printf("ready\n"); }
tracepoint:sock:inet_sock_set_state /args->protocol == 6 && args->dport == 443/ {
    if (args->newstate == 2 && pid == TARGET) {
        @port[args->skaddr] = args->sport;
        @owner[tid] = 1;
        @thread[args->skaddr] = tid;
    }
    if (@port[args->skaddr]) {
        printf("tcp %llu %u state %d %d %d\n", nsecs, args->sport, args->oldstate, args->newstate, @thread[args->skaddr]);
        if (args->newstate == 7) { delete(@port[args->skaddr]); delete(@thread[args->skaddr]); }
    }
}
tracepoint:tcp:tcp_receive_reset /@port[args->skaddr]/ {
    printf("tcp %llu %u resetRx %llu 0 %d\n", nsecs, args->sport, args->sock_cookie, @thread[args->skaddr]);
}
tracepoint:tcp:tcp_send_reset /@port[args->skaddr]/ {
    printf("tcp %llu %u resetTx %u 0 %d\n", nsecs, @port[args->skaddr], args->reason, @thread[args->skaddr]);
}
tracepoint:tcp:tcp_retransmit_skb /@port[args->skaddr]/ {
    printf("tcp %llu %u retransmit %d 0 %d\n", nsecs, args->sport, args->err, @thread[args->skaddr]);
}
tracepoint:skb:kfree_skb /@port[args->rx_sk]/ {
    printf("tcp %llu %u drop %u 0 %d\n", nsecs, @port[args->rx_sk], args->reason, @thread[args->rx_sk]);
}
tracepoint:sched:sched_switch /@owner[args->prev_pid] || @owner[args->next_pid]/ {
    if (@owner[args->prev_pid]) { @out[args->prev_pid] = nsecs; }
    if (@out[args->next_pid]) {
        $duration = nsecs - @out[args->next_pid];
        if ($duration > 1000000) { printf("offCpu %llu %d %llu\n", nsecs, args->next_pid, $duration); }
        delete(@out[args->next_pid]);
    }
}
tracepoint:sched:sched_process_exit /@owner[tid]/ {
    delete(@owner[tid]); delete(@out[tid]);
}
tracepoint:sched:sched_wakeup /@owner[args->pid]/ {
    printf("wake %llu %d %d\n", nsecs, args->pid, args->target_cpu);
}
tracepoint:syscalls:sys_exit_connect /pid == TARGET/ {
    printf("connect %llu %d %d\n", nsecs, tid, args->ret);
}
END { clear(@port); clear(@owner); clear(@out); clear(@thread); }
""".replace("TARGET", str(pid))


def traceLine(recorder, source, line):
    if "lost " in line.lower() or "dropped by kernel" in line:
        recorder.traceLost += 1
        recorder.event("traceLoss", source=source, counts=re.findall(r"\d+", line)[:6])
        return
    if line == "ready" or "listening on " in line:
        recorder.sources[source] = "active"
        notice(f"source={source} active")
        return
    if source == "tcpdump":
        match = re.search(r"^(\d+)\.(\d+) .*?\bIP6? (\S+)\.(\d+) > (\S+)\.(\d+): Flags \[([^\]]+)\]", line)
        if not match:
            return
        seconds, fraction, src, sport, dst, dport, flags = match.groups()
        wallNs = int(seconds) * second + int(fraction.ljust(9, "0")[:9])
        at = wallNs + time.monotonic_ns() - time.time_ns()
        for name, stream in recorder.streams.items():
            local = (stream.get("localIp"), stream.get("localPort"))
            remote = (stream.get("remoteIp"), stream.get("remotePort"))
            direction = "Rx" if (src, sport) == remote and (dst, dport) == local else "Tx"
            if direction == "Tx" and ((src, sport) != local or (dst, dport) != remote):
                continue
            action = "Fin" if "F" in flags else "Reset" if "R" in flags else "Syn"
            recorder.kernel(name, "Packet" + action + direction, at, packetUtcNs=wallNs, flags=flags)
        return
    parts = line.split()
    if len(parts) == 4 and parts[0] in ("offCpu", "wake", "connect"):
        field = {"offCpu": "durationNs", "wake": "cpu", "connect": "result"}[parts[0]]
        for name, tid in recorder.tids.items():
            if tid == int(parts[2]):
                recorder.event(parts[0], stream=name, atNs=int(parts[1]), **{field: int(parts[3])})
    if len(parts) != 7 or parts[0] != "tcp":
        return
    _, at, port, kind, a, b, owner = parts
    matches = [(name, s) for name, s in recorder.streams.items() if s.get("localPort") == port]
    if len(matches) != 1:
        return
    name, stream = matches[0]
    if recorder.tids.get(name) != int(owner):
        return
    if kind == "resetRx" and a != stream.get("socketCookie"):
        return
    action = {"resetRx": "TcpResetAccepted", "resetTx": "TcpResetSent", "drop": "SocketDrop",
              "retransmit": "TcpRetransmit", "state": "TcpState"}[kind]
    if kind == "state" and b == "8":
        action = "TcpPassiveClose"
    recorder.kernel(name, action, int(at), args=[int(a), int(b)])


def startTraces(selector, recorder, children):
    device = next((s.split()[0] for s in read("/proc/net/route")[1:] if s.split()[1] == "00000000"), "any")
    for source, options in [
        ("tcpdump", ["-i", device, "-p", "-tt", "-l", "-nn", "-s", "96",
                     "tcp port 443 and (tcp[tcpflags] & (tcp-syn|tcp-fin|tcp-rst) != 0)"]),
        ("bpftrace", ["-q", "-B", "line", "-e", traceProgram(recorder.pid)])
    ]:
        binary = shutil.which(source)
        if not binary:
            recorder.sources[source] = "notInstalled"
            continue
        args = [binary] + options
        if os.geteuid() != 0:
            args = ["/usr/bin/sudo", "-n", "--"] + args
        try:
            child = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                     stderr=subprocess.STDOUT, start_new_session=True)
            children.append(child)
            selector.register(child.stdout, selectors.EVENT_READ, source)
            recorder.sources[source] = "starting"
        except OSError as error:
            recorder.sources[source] = "unavailable"
            recorder.failed(source, error)


def routeEvents(recorder, netlink):
    packet = netlink.recv(65536)
    offset = 0
    while offset + 16 <= len(packet):
        size, kind = struct.unpack_from("=IH", packet, offset)
        if size < 16 or offset + size > len(packet):
            raise ValueError("Invalid netlink header")
        event = {16: "link", 17: "deleteLink", 20: "address", 21: "deleteAddress",
                 24: "route", 25: "deleteRoute"}.get(kind)
        if event:
            recorder.event("netlink", change=event, family=packet[offset + 16] if size > 16 else None)
        offset += (size + 3) & ~3


def monitor(recorder, selector, kernel, children):
    selector.register(0, selectors.EVENT_READ, "application")
    try:
        routes = socket.socket(socket.AF_NETLINK, socket.SOCK_RAW, socket.NETLINK_ROUTE)
        routes.bind((0, 1 | 0x10 | 0x40 | 0x100 | 0x400))
        selector.register(routes, selectors.EVENT_READ, "netlink")
        recorder.sources["netlink"] = "active"
    except OSError as error:
        recorder.failed("netlink", error)
    if kernel:
        try:
            startTraces(selector, recorder, children)
        except OSError as error:
            recorder.failed("trace", error)
    notice(f"pid={os.getpid()} sinkPid={os.getppid()} directory={recorder.directory} sources={recorder.sources}")
    nextHost = nextEna = 0
    buffers = collections.defaultdict(bytes)
    while True:
        now = time.monotonic_ns()
        if kernel and "starting" not in recorder.sources.values():
            try:
                os.write(0, b"1")
            except OSError:
                pass
            kernel = False
        if recorder.report and now >= recorder.deadline:
            try:
                recorder.finish("windowComplete")
            except OSError as error:
                recorder.writeFailure(error)
        if now >= nextHost:
            recorder.runSample("host", recorder.host)
            recorder.runSample("tcp", lambda: tcpSamples(recorder.streams))
            nextHost = now + second
        if now >= nextEna:
            recorder.runSample("ena", recorder.ena)
            nextEna = now + 5 * second
        for key, _ in selector.select(max(0, (nextHost - time.monotonic_ns()) / second)):
            source = key.data
            try:
                if source == "application":
                    packet = os.read(0, 8192)
                    if not packet:
                        return
                    recorder.application(packet)
                elif source == "netlink":
                    routeEvents(recorder, key.fileobj)
                else:
                    chunk = os.read(key.fd, 65536)
                    if not chunk:
                        selector.unregister(key.fileobj)
                        recorder.sources[source] = "exited"
                        notice(f"source={source} exited")
                        continue
                    lines = (buffers[source] + chunk).split(b"\n")
                    buffers[source] = lines.pop()[-4096:]
                    for line in lines:
                        traceLine(recorder, source, line.decode(errors="replace").strip())
            except (OSError, ValueError, KeyError) as error:
                recorder.failed(source, error)
                if source == "application" and isinstance(error, OSError):
                    return


def terminate(signum, frame):
    raise SystemExit(0)


def main():
    os.umask(0o077)
    signal.signal(signal.SIGINT, signal.SIG_IGN)
    signal.signal(signal.SIGTERM, terminate)
    root = Path.cwd()
    if root.name == "bin":
        root = root.parent
    recorder = Recorder(root / "logs" / "incidents")
    children = []
    try:
        with selectors.DefaultSelector() as selector:
            monitor(recorder, selector, "--kernel" in sys.argv, children)
    finally:
        for child in children:
            if child.poll() is None:
                child.terminate()
        for child in children:
            try:
                child.wait(timeout=2)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait()
        recorder.finish("sinkExited")


if __name__ == "__main__":
    main()
