import contextlib
import io
import json
import pathlib
import struct
import sys
import tempfile
import unittest


sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "benchmark"))
from ArchiveAudit import compare, inspect


def generate(path, offset):
    path.mkdir()
    with (path / "probe-1-messages.bin").open("wb") as messages, (path / "probe-1-consumer.bin").open("wb") as consumer:
        for lane in range(4):
            kind = "difference_depth_stream" if lane % 2 else "trade_stream"
            suffix = "@depth@100ms" if lane % 2 else "@trade"
            market = "spot" if lane < 2 else "usd_m_futures"
            unit = 1000 if lane < 2 else 1000000
            for i, symbol in enumerate(["btcusdt", "ethusdt"]):
                rows = []
                for key in range(1, 4):
                    rx = 10**18 + 10**7 * (i * 3 + key) + offset
                    event = key if key != 2 else key + offset
                    data = dict(s=symbol.upper(), E=event)
                    data.update(dict(U=key, u=key, pu=key - 1) if lane % 2 else dict(t=key))
                    rows.append(dict(stream=symbol + suffix, data=data, _E=rx // unit))
                    messages.write(struct.pack("<8Q", lane * 2, rx, 8, 0, 0, 0, rx + 30, rx + 40))
                    consumer.write(struct.pack("<6Q16s", lane * 2, rx, 8, rx + 60 + offset, event, key, symbol.encode()))
                name = f"binance_{kind}_{market}_{symbol}_01-01-2026T01-01-01Z.json"
                (path / name).write_text(json.dumps(rows))


class ArchiveAuditTest(unittest.TestCase):
    def testMatchedEvents(self):
        with tempfile.TemporaryDirectory() as directory, contextlib.redirect_stdout(io.StringIO()) as output:
            left = pathlib.Path(directory) / "left"
            right = pathlib.Path(directory) / "right"
            generate(left, 12)
            generate(right, 0)
            compare(inspect(left, left), inspect(right, right))
            self.assertEqual(output.getvalue().count("kernel_RX_equal_E_ns n=2 min=12 max=12"), 8)
            self.assertEqual(output.getvalue().count("kernel_RX_to_QFeeder_different_E_ns n=1 min=12 max=12"), 8)
            self.assertEqual(output.getvalue().count("kernel_QFeeder_equal_E_ns n=2 min=24 max=24"), 8)
            archive = next(left.glob("*.json"))
            rows = json.loads(archive.read_text())
            archive.write_text(json.dumps(rows[1:]))
            with self.assertRaisesRegex(SystemExit, "Discontinuities"):
                inspect(left, left)
            archive.write_text(json.dumps(rows))
            trace = left / "probe-1-consumer.bin"
            contents = trace.read_bytes()
            trace.write_bytes(contents.replace(b"btcusdt", b"ethusdt"))
            with self.assertRaisesRegex(SystemExit, "Duplicate ID"):
                inspect(left, left)
            trace.write_bytes(contents[64:])
            with self.assertRaisesRegex(SystemExit, "Invalid publication order"):
                inspect(left, left)


if __name__ == "__main__":
    unittest.main()
