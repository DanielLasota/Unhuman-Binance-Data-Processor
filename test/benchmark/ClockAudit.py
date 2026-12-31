import argparse
import os
import pathlib
import re
import stat
import statistics
import time


def measure(device, count):
    if not re.fullmatch(r"/dev/ptp[0-9]+", device):
        raise SystemExit("Expected /dev/ptpN")
    ena = pathlib.Path("/sys/class/ptp", pathlib.Path(device).name, "device").resolve(strict=True)
    bound = ena / "phc_error_bound"
    if (ena / "driver").resolve(strict=True).name != "ena" or not bound.is_file():
        raise SystemExit("Expected an ENA PHC with reported error bounds")
    descriptor = os.open(device, os.O_RDONLY | os.O_NOFOLLOW | os.O_CLOEXEC)
    try:
        if not stat.S_ISCHR(os.fstat(descriptor).st_mode):
            raise SystemExit("Expected a clock device")
        clock = (~descriptor << 3) | 3
        print("ENA", ena.name, "PHC resolution_ns", round(time.clock_getres(clock) * 1e9),
              "Realtime resolution_ns", round(time.clock_getres(time.CLOCK_REALTIME) * 1e9))
        print("midpoint_ns bracket_ns midpoint-minus-PHC_ns bound_ns")
        values = []
        for index in range(count):
            if index:
                time.sleep(0.1)
            before = time.time_ns()
            stamp = time.clock_gettime_ns(clock)
            after = time.time_ns()
            if before > after:
                raise SystemExit("CLOCK_REALTIME moved backwards")
            midpoint = (before + after) // 2
            values.append((after - before, midpoint - stamp, int(bound.read_text())))
            print(midpoint, *values[-1])
        print("minimum_bracket", *min(values))
        print("median", *(statistics.median(column) for column in zip(*values)))
        print("maximum", *(max(column) for column in zip(*values)))
    finally:
        os.close(descriptor)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("device")
    parser.add_argument("--samples", type=int, default=40)
    args = parser.parse_args()
    if args.samples < 1:
        parser.error("Positive sample count required")
    measure(args.device, args.samples)
