import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch


sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
import FlightRecorder as flight


class FlightRecorderTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)
        self.recorder = flight.Recorder(self.directory)
        self.at = time.monotonic_ns()
        self.connection = "localIp=10.0.0.1 localPort=31000 remoteIp=10.0.0.2 remotePort=443 socketCookie=101"
        self.send("starting")
        self.send("connected", self.connection)

    def send(self, event, details="", offset=0):
        self.recorder.application(f"{self.at + offset}\t2\t45\t{event}\tTrade\t{details}".encode())

    def report(self):
        self.recorder.finish("test")
        path, = self.directory.glob("ws-*.jsonl")
        return [json.loads(line) for line in path.read_bytes().splitlines()]

    def testRecovery(self):
        self.assertFalse(list(self.directory.iterdir()))
        flight.traceLine(self.recorder, "bpftrace", f"tcp {self.at - 1} 31000 resetRx 101 0 45")
        self.send("failure", "curlCode=0 EOF socketCookie=101 frameMissingPayloadBytes=3")
        self.send("detected", offset=4761000000)
        self.send("reconnecting", offset=5762000000)
        self.send("connected", self.connection.replace("101", "202"), 5801000000)
        rows = self.report()
        self.assertEqual(rows[-2]["recoveryMs"], {"detected": 4761, "reconnecting": 5762, "connected": 5801})
        self.assertEqual(rows[-2]["inferred"], "InboundTcpReset")
        self.assertIn("IncompleteFrame", rows[-2]["observed"])
        self.assertEqual(rows[-1]["quality"]["applicationDrops"], 2)

    def testUnknownAndReuse(self):
        flight.traceLine(self.recorder, "bpftrace", f"tcp {self.at} 31000 resetRx 100 0 45")
        self.send("failure", "curlCode=0 EOF socketCookie=101")
        flight.traceLine(self.recorder, "bpftrace", f"tcp {self.at + 1} 31000 resetTx 1 0 45")
        self.send("reconnecting")
        self.send("connected", self.connection.replace("101", "202"))
        flight.traceLine(self.recorder, "bpftrace", f"tcp {self.at} 31000 resetRx 202 0 45")
        summary = self.report()[-2]
        self.assertEqual(summary["observed"], ["TransportEof"])
        self.assertEqual(summary["inferred"], "Unknown")

    def testPacketFilter(self):
        packet = "1790000000.000123 IP 10.0.0.2.443 > 10.0.0.1.31000: Flags [F.], seq 42"
        flight.traceLine(self.recorder, "tcpdump", packet.replace("10.0.0.2", "10.0.0.3"))
        flight.traceLine(self.recorder, "tcpdump", packet)
        self.send("failure", "socketCookie=101 tcpState=8")
        rows = self.report()
        self.assertEqual([row["action"] for row in rows if row["kind"] == "kernel"], ["PacketFinRx"])
        self.assertEqual(rows[-2]["inferred"], "InboundTcpFin")

    def testRecordingFailure(self):
        with patch.object(Path, "open", side_effect=OSError(28, "Disk full")):
            self.send("failure", "curlCode=0 EOF")
        self.assertIsNone(self.recorder.report)
        self.send("failure", "curlCode=0 EOF")
        self.assertEqual(self.report()[-1]["quality"]["sampleFailures"]["report"], 1)

    def testBoundedHistory(self):
        history = flight.History(500)
        history.add(0, b"x" * 100)
        history.add(1, b"y" * 100)
        self.assertEqual(history.evicted, 1)
        history.add(2 + flight.before, b"z")
        self.assertEqual(len(history.rows), 1)
        self.assertEqual(history.evicted, 1)

    def testTcpCookies(self):
        with patch.object(flight, "command", return_value=["ESTAB sk:65 timer", "ESTAB sk:66 unrelated"]):
            result = flight.tcpSamples(self.recorder.streams)
            self.assertEqual(result["Trade"]["tcp"], "ESTAB sk:65 timer")

    @unittest.skipUnless(sys.platform == "linux", "Linux IPC")
    def testProcess(self):
        parent, child = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        with child, parent:
            process = subprocess.Popen([sys.executable, "-I", flight.__file__], cwd=self.directory, stdin=child)
            try:
                parent.sendall(f"{self.at}\t0\t1\tfailure\tTest\tcurlCode=0 EOF".encode())
                parent.close()
                self.assertEqual(process.wait(timeout=12), 0)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
        path, = self.directory.glob("logs/incidents/ws-*.jsonl")
        self.assertEqual(os.stat(path).st_mode & 0o077, 0)
        self.assertEqual(json.loads(path.read_bytes().splitlines()[-1])["reason"], "sinkExited")


if __name__ == "__main__":
    if len(sys.argv) == 2 and Path(sys.argv[1]).is_file():
        with tempfile.TemporaryDirectory() as working:
            env = dict(os.environ, UBDP_LOOPBACK_RECORDER="1", UBDP_KERNEL_TRACE="0")
            result = subprocess.run([sys.argv[1]], cwd=working, env=env, stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, timeout=20)
            print(result.stdout.decode(errors="replace"))
            result.check_returncode()
            path, = Path(working).glob("logs/incidents/ws-*.jsonl")
            rows = [json.loads(line) for line in path.read_bytes().splitlines()]
            assert rows[-1]["kind"] == "end" and rows[-1]["quality"]["applicationDrops"] == 0
            assert rows[-2]["inferred"] == "PeerTlsShutdown"
            assert "IncompleteFrame" in rows[-2]["observed"]
            assert "private" not in path.read_text()
    else:
        unittest.main()
