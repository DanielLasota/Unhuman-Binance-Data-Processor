import contextlib
import io
import json
import pathlib
import struct
import sys
import tempfile
import unittest
import zipfile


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
    def testZippedSnapshotBridges(self):
        with tempfile.TemporaryDirectory() as directory, contextlib.redirect_stdout(io.StringIO()) as output:
            path = pathlib.Path(directory) / "snapshots"
            generate(path, 0)
            with self.assertRaisesRegex(SystemExit, "Missing snapshot bridge on 4"):
                inspect(path, path, True)
            for market in ["spot", "usd_m_futures"]:
                for symbol in ["btcusdt", "ethusdt"]:
                    name = f"binance_depth_snapshot_{market}_{symbol}_01-01-2026T01-01-00Z.json"
                    (path / name).write_text(json.dumps(dict(lastUpdateId=3, _rq=1, _rc=2)))
            with self.assertRaisesRegex(SystemExit, "Missing snapshot bridge on 2"):
                inspect(path, path, True)
            for item in path.glob("*snapshot_spot*.json"):
                item.write_text(json.dumps(dict(lastUpdateId=2, _rq=1, _rc=2)))
            for item in path.glob("*.json"):
                with zipfile.ZipFile(item.with_suffix(".zip"), "x", zipfile.ZIP_DEFLATED) as archive:
                    archive.write(item, item.name)
                item.unlink()
            self.assertEqual(len(inspect(path, path, True)), 8)
            self.assertIn("bridge 1 btcusdt S 2 U 3 u 3", output.getvalue())
            self.assertIn("bridge 3 ethusdt S 3 U 3 u 3", output.getvalue())
            item = next(path.glob("*trade*.zip"))
            raw = item.with_suffix(".json")
            raw.write_text("[]")
            with self.assertRaisesRegex(SystemExit, "Duplicate archive"):
                inspect(path, None)
            raw.unlink()
            with zipfile.ZipFile(item, "a") as archive:
                archive.writestr("another.json", "[]")
            with self.assertRaisesRegex(SystemExit, "one matching JSON"):
                inspect(path, None)
            with zipfile.ZipFile(item, "w") as archive:
                archive.writestr(raw.name, "[]")
            with self.assertRaisesRegex(SystemExit, "nonempty message"):
                inspect(path, None)

    def testGapsRemainFailures(self):
        with tempfile.TemporaryDirectory() as directory, contextlib.redirect_stdout(io.StringIO()) as output:
            path = pathlib.Path(directory) / "gap"
            generate(path, 0)
            item = next(path.glob("*trade*.json"))
            rows = json.loads(item.read_text())
            item.write_text(json.dumps(rows[::2]))
            with self.assertRaisesRegex(SystemExit, "Discontinuities"):
                inspect(path, None)
            self.assertIn("missing_trade_ids 1", output.getvalue())
            self.assertIn("rx_delta_ns 20000000", output.getvalue())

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
