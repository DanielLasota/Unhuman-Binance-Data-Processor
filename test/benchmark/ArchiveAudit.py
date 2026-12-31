import argparse
import collections
import datetime
import json
import pathlib
import re
import sys
from StageProbe import rows, show


pattern = re.compile(r"binance_(trade_stream|difference_depth_stream)_(spot|usd_m_futures)_(.+)_(.{20})\.json")
timestamp = "%d-%m-%YT%H-%M-%SZ"


def inspect(directory, trace):
    samples = collections.defaultdict(collections.deque)
    if trace:
        for channel, ns, _, _, event, key, *_ in rows(trace, "consumer"):
            divisor = 1000 if channel < 4 else 1000000
            samples[channel // 2, event, key, (ns + divisor // 2) // divisor].append(ns)
        if not samples:
            sys.exit("Missing consumer trace")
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
    streams = {}
    errors = 0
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
                    candidates = samples[lane, event, key, stamp]
                    if not candidates:
                        sys.exit(f"No matching receive stamp for {lane} {symbol} {key}")
                    ns = candidates.popleft()
                else:
                    ns = stamp * unit
                messages[key] = raw, event, ns
                offsets.append(ns - event * unit)
        errors += broken + (len(offsets) != len(messages))
        streams[lane, symbol] = messages
        print(lane, name, "records", len(offsets), "breaks", broken, "time_regressions", backwards)
        show("RX-E_ns", offsets)
    if trace:
        print("unarchived ingress records including overlap", sum(len(v) for v in samples.values()))
    if errors:
        sys.exit("Discontinuities in the archive")
    return streams


def compare(dpdk, kernel):
    for lane, symbol in sorted(dpdk):
        left, right = dpdk[lane, symbol], kernel[lane, symbol]
        matched = left.keys() & right.keys()
        same, different = [], []
        mismatch = 0
        for key in matched:
            a, e1, rx1 = left[key]
            b, e2, rx2 = right[key]
            if a != b:
                mismatch += 1
                continue
            (same if e1 == e2 else different).append(rx1 - rx2)
        print(lane, symbol, "matched_ID", len(matched), "payload_diff", mismatch,
              "DPDK_only", len(left) - len(matched), "kernel_only", len(right) - len(matched))
        show("DPDK_minus_kernel_RX_ns_equal_E", same)
        show("DPDK_minus_kernel_RX_ns_different_E", different)
        if not same and not different:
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
