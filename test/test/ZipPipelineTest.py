import pathlib
import subprocess
import sys
import tempfile
import time


sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "benchmark"))
from ArchiveAudit import inspect


def verify(directory, start, end, requireBridges=False):
    if list(directory.glob("*.part")) or list(directory.glob("binance_*.json")):
        sys.exit("Unexpected temporary file or uncompressed output")
    streams = inspect(directory, None, requireBridges)
    if set(streams) != {(lane, "btcusdt") for lane in range(4)}:
        sys.exit("Unexpected archive routing")
    for lane, batch in enumerate((2, 48, 4, 24)):
        records = streams[lane, "btcusdt"]
        if list(records) != list(range(1, 768 * batch + 1)):
            sys.exit(f"Missing, reordered or duplicated payloads in lane {lane}")
        unit = 1000 if lane < 2 else 1000000
        for key, (payload, event, stamp) in records.items():
            sequence = dict(U=key, u=key, pu=key - 1) if lane % 2 else dict(t=key)
            if payload != dict(s="BTCUSDT", a=[], b=[], **sequence) or event != key:
                sys.exit(f"Corrupt payload in lane {lane} at ID {key}")
            if not start - unit <= stamp.rx <= end + unit:
                sys.exit(f"Invalid RX timestamp units in lane {lane}")
    print("Verified 59,904 records in", len(list(directory.glob("binance_*.zip"))), "ZIPs")
    return streams


if __name__ == "__main__":
    binary = pathlib.Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as directory:
        start = time.time_ns()
        subprocess.run([binary, "archive"], cwd=directory, check=True)
        verify(pathlib.Path(directory), start, time.time_ns())
