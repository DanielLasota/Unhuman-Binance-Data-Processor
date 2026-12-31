import argparse
import collections
import datetime
import json
import pathlib
import re
import struct
import sys
from StageProbe import rows, show


pattern = re.compile(r"binance_(trade_stream|difference_depth_stream)_(spot|usd_m_futures)_(.+)_(.{20})\.json")
timestamp = "%d-%m-%YT%H-%M-%SZ"
Times = collections.namedtuple("Times", "rx before published consumed", defaults=(None,) * 3)


def timings(trace):
    ingress = collections.defaultdict(collections.deque)
    for channel, ns, size, _, _, _, before, after in sorted(rows(trace, "messages"), key=lambda row: row[7]):
        ingress[channel].append((ns, size, before, after))
    for channel, ns, size, end, event, key, lo, hi in rows(trace, "consumer"):
        if not ingress[channel]:
            sys.exit("Consumer without a matching publication")
        stamp, length, before, after = ingress[channel].popleft()
        if (ns, size) != (stamp, length) or not 0 < before <= min(end, after):
            sys.exit("Invalid publication order or timestamps")
        symbol = struct.pack("<QQ", lo, hi).rstrip(b"\0").decode("ascii")
        yield channel, symbol, event, key, Times(ns, before, after, end)
    if any(ingress.values()):
        sys.exit("Published messages missing from consumer trace")


def inspect(directory, trace):
    samples = collections.defaultdict(collections.deque)
    sources = collections.defaultdict(set)
    inputs = collections.defaultdict(list)
    for path in directory.glob("binance_*.json"):
        if path.name.startswith("binance_depth_snapshot"):
            data = json.loads(path.read_text())
            if not data["lastUpdateId"] or not 0 < data["_rq"] <= data["_rc"]:
                sys.exit("Invalid snapshot timestamps or update ID")
            print(path.name, "snapshot request ms", data["_rc"] - data["_rq"])
            continue
        match = pattern.fullmatch(path.name)
        if not match:
            sys.exit(f"Unexpected archive name {path.name}")
        kind, market, symbol, date = match.groups()
        lane = 2 * (market != "spot") + (kind != "trade_stream")
        inputs[lane, symbol].append((datetime.datetime.strptime(date, timestamp), path))
    if set(lane for lane, _ in inputs) != set(range(4)):
        sys.exit("Expected all four WSS lanes")
    if trace:
        for channel, symbol, event, key, times in timings(trace):
            lane = channel // 2
            if not symbol:
                symbols = [s for i, s in inputs if i == lane]
                if len(symbols) != 1:
                    sys.exit("Missing symbol in a multi-symbol trace")
                symbol = symbols[0]
            divisor = 1000 if lane < 2 else 1000000
            samples[lane, symbol, event, key, (times.rx + divisor // 2) // divisor].append(times)
            if channel in sources[lane, symbol, key]:
                sys.exit(f"Duplicate ID in ingress channel {channel} {symbol} {key}")
            sources[lane, symbol, key].add(channel)
        if not samples:
            sys.exit("Missing consumer trace")
    streams = {}
    errors = ambiguous = 0
    for (lane, symbol), files in sorted(inputs.items()):
        unit = 1000 if lane < 2 else 1000000
        trade = lane % 2 == 0
        name = symbol + ("@trade" if trade else "@depth@100ms")
        last = None
        previous = 0
        messages = {}
        broken = backwards = 0
        offsets = []
        for _, path in sorted(files):
            for message in json.loads(path.read_text()):
                raw = message["data"]
                if message["stream"] != name or raw["s"].lower() != symbol:
                    sys.exit(f"Misrouted record in {path.name}")
                key = raw["t" if trade else "u"]
                if not trade and raw["U"] > key:
                    sys.exit("Invalid depth range")
                if last is not None:
                    continuous = key == last + 1 if trade else (
                        raw["U"] <= last + 1 <= key if lane == 1 else raw["pu"] == last and key > last
                    )
                    if not continuous:
                        broken += 1
                        if broken <= 3:
                            print("gap", lane, symbol, last, key)
                last = key
                event = raw.pop("E")
                stamp = message["_E"]
                backwards += stamp < previous
                previous = stamp
                if trace:
                    candidates = samples[lane, symbol, event, key, stamp]
                    if not candidates:
                        sys.exit(f"No matching receive stamp for {lane} {symbol} {key}")
                    times = candidates.popleft()
                    if candidates:
                        ambiguous += 1
                        times = Times(stamp * unit)
                else:
                    times = Times(stamp * unit)
                messages[key] = raw, event, times
                offsets.append(times.rx - event * unit)
        errors += broken + (len(offsets) != len(messages))
        streams[lane, symbol] = messages
        print(lane, name, "records", len(offsets), "breaks", broken, "time_regressions", backwards)
        show("RX-E_ns", offsets)
    if trace:
        saved = {(lane, symbol, key) for (lane, symbol), messages in streams.items() for key in messages}
        unexplained = sum(len(values) for (lane, symbol, _, key, _), values in samples.items()
                          if (lane, symbol, key) not in saved or len(sources[lane, symbol, key]) < 2)
        print("unarchived ingress records including overlap", sum(len(v) for v in samples.values()),
              "ambiguous rounded timestamps", ambiguous, "unexplained", unexplained)
        errors += unexplained
    if errors:
        sys.exit("Discontinuities in the archive")
    return streams


def compare(dpdk, kernel):
    if set(dpdk) != set(kernel):
        sys.exit("Reference symbol or stream set differs")
    for lane, symbol in sorted(dpdk):
        left, right = dpdk[lane, symbol], kernel[lane, symbol]
        matched = left.keys() & right.keys()
        pairs = collections.defaultdict(list)
        mismatch = 0
        for key in matched:
            a, e1, x = left[key]
            b, e2, y = right[key]
            if a != b:
                mismatch += 1
                continue
            suffix = "_equal_E" if e1 == e2 else "_different_E"
            if x.before is None or y.before is None:
                unit = 1000 if lane < 2 else 1000000
                delta = (x.rx + unit // 2) // unit - (y.rx + unit // 2) // unit
                pairs["rounded_RX" + suffix].append(delta * unit)
                continue
            pairs["RX" + suffix].append(x.rx - y.rx)
            pairs["SRB" + suffix].append(x.published - y.published)
            pairs["QFeeder" + suffix].append(x.consumed - y.consumed)
            pairs["RX_to_SRB" + suffix].append((x.published - x.rx) - (y.published - y.rx))
            pairs["RX_to_QFeeder" + suffix].append((x.consumed - x.rx) - (y.consumed - y.rx))
            pairs["SRB_to_QFeeder_upper" + suffix].append((x.consumed - x.before) - (y.consumed - y.before))
        print(lane, symbol, "matched_ID", len(matched), "payload_diff", mismatch,
              "DPDK_only", len(left) - len(matched), "kernel_only", len(right) - len(matched))
        for label, samples in sorted(pairs.items()):
            show("DPDK_minus_kernel_" + label + "_ns", samples)
        if not pairs:
            sys.exit("No matched events")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("archive", type=pathlib.Path)
    parser.add_argument("--trace", type=pathlib.Path)
    parser.add_argument("--reference", type=pathlib.Path)
    parser.add_argument("--reference-trace", type=pathlib.Path)
    args = parser.parse_args()
    current = inspect(args.archive, args.trace)
    if args.reference:
        compare(current, inspect(args.reference, args.reference_trace))
