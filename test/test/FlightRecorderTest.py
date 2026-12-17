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

    def window(self, lane, lag, kernel=1797482515444000000, position=500, peak=False):
        packet = flight.windowPacket.pack(ord("P" if peak else "L"), lane, kernel, kernel + 30, kernel + 50,
                                          kernel + 70, position, 6, 1024, 6, 5, -10, lag, 1000000, kernel,
                                          kernel + 30, kernel + 50, 1, 3)
        self.recorder.application(packet)

    def testLatencyWithoutDisconnect(self):
        self.send("starting", "lane=2")
        self.send("connected", self.connection)
        self.recorder.application(f"{self.at}\t0\t46\tstarting\tDepth\tlane=8".encode())
        self.recorder.application(f"{self.at}\t0\t46\tconnected\tDepth\tsocketCookie=102".encode())
        self.recorder.application(f"{self.at}\t0\t47\tconnected\tQuiet\tsocketCookie=103".encode())
        kernel = 1797482515444000000
        self.recorder.application(flight.feederPacket.pack(ord("F"), 2, kernel, 500, kernel + 90, 2))
        self.window(2, 68000000, peak=True)
        self.assertIsNotNone(self.recorder.report)
        self.window(2, 68000000)
        self.window(8, 2000000, kernel + 300)
        self.recorder.application(flight.feederPacket.pack(ord("F"), 8, kernel + 300, 500, kernel + 400, 3))
        rows = self.report()
        trigger, = [r for r in rows if r["kind"] == "latencyTrigger"]
        self.assertEqual((trigger["reason"], trigger["cookie"], trigger["lagNs"]), ("high", "101", 68000000))
        self.assertEqual(rows[-2]["maxLagNs"], {"Trade": 68000000, "Depth": 2000000})
        self.assertEqual(rows[-2]["noSample"], ["Quiet"])
        self.assertEqual(rows[-1]["quality"]["pendingStages"], 0)
        self.assertEqual(rows[-1]["quality"]["applicationDrops"], 3)
        sample, = [r for r in rows if r["kind"] == "latency" and r["stream"] == "Trade"]
        self.assertEqual((sample["messages"], sample["missingT"], sample["minLagNs"]), (6, 1, -10))
        self.assertEqual((sample["kernelToRecvNs"], sample["recvToPlaintextNs"]), (30, 20))
        self.assertEqual([r["frameToFeederNs"] for r in rows if r["kind"] == "stages"], [20, 30])

    def testPositionMismatchAndFailure(self):
        self.window(2, 100000000, position=600)
        self.recorder.application(flight.feederPacket.pack(ord("F"), 2, 1797482515444000000, 500, 35, 3))
        self.send("failure", "curlCode=0 EOF socketCookie=101")
        rows = self.report()
        self.assertFalse(any(r["kind"] == "stages" for r in rows))
        self.assertEqual(rows[-2]["observed"], ["TransportEof"])
        self.assertEqual(rows[-1]["quality"]["pendingStages"], 2)

    def testLocalDelayAndDrops(self):
        self.recorder.application(flight.feederPacket.pack(ord("F"), 2, 1, 600, 68000001, 7))
        self.assertIsNotNone(self.recorder.report)
        self.window(2, 1000000, kernel=1, position=600)
        rows = self.report()
        self.assertEqual(rows[-1]["quality"]["applicationDrops"], 7)
        self.assertEqual(rows[-2]["kernelToFeederNs"], {"lane=2": 68000000})
        self.assertTrue(any(r["kind"] == "localLatencyTrigger" for r in rows))
        self.assertFalse(any(r["kind"] == "latencyTrigger" for r in rows))

    def testAlarm(self):
        alarm = flight.LatencyAlarm()
        for i in range(100):
            self.assertIsNone(alarm.observe(i * flight.windowNs, 3000000, False))
        self.assertIsNone(alarm.observe(100 * flight.windowNs, 26000000, False))
        self.assertEqual(alarm.observe(101 * flight.windowNs, 26000000, True), "relative")
        self.assertIsNone(alarm.observe(101 * flight.windowNs, 100000000, False))
        for i in range(10):
            alarm.observe((102 + i) * flight.windowNs, 2000000, False)
        self.assertIsNone(alarm.observe(112 * flight.windowNs, 100000000, True))
        with patch.object(time, "monotonic_ns", return_value=alarm.nextReport):
            self.assertEqual(alarm.observe(113 * flight.windowNs, 100000000, True), "critical")

    def testTcpSequence(self):
        incoming = " IP 10.0.0.2.443 > 10.0.0.1.31000: Flags [.], "
        outgoing = " IP 10.0.0.1.31000 > 10.0.0.2.443: Flags [.], "

        def trace(at, line):
            flight.traceLine(self.recorder, "tcpdump", f"1790000000.{at:06d}" + line)

        for i, seq in enumerate([4294967286, 0, 30, 20, 10, 10]):
            trace(i * 500, incoming + f"seq {seq}:{(seq + 10) % 2**32}, win 3, length 10")
        for i in range(2):
            trace(4000 + i, outgoing + "ack 10, win 72, options [sack 1 {30:40}], length 0")
        trace(4010, outgoing + "ack 10, win 0, length 0")
        self.send("failure", "socketCookie=101")
        self.send("reconnecting")
        self.send("connected", self.connection.replace("101", "202"))
        trace(11000, incoming + "seq 900:910, win 3, length 10")
        old, new = [r for r in self.report() if r["kind"] == "tcpWindow"]
        self.assertEqual((old["gaps"], old["gapBytes"], old["lateBytes"], old["overlapBytes"]), (1, 20, 20, 10))
        self.assertEqual((old["openGaps"], old["maxGapFillNs"]), (0, 1000000))
        self.assertEqual((old["sackAcks"], old["zeroWindows"], old["duplicateAckCandidates"]), (2, 1, 1))
        self.assertEqual((new["cookie"], new["rxBytes"], new["openGaps"]), ("202", 10, 0))
        self.assertNotIn("gaps", new)


    def testDetailBudgetProtectsFailures(self):
        with patch.object(flight, "maxReportBytes", 1024 * 1024):
            self.window(2, 68000000)
            self.send("failure", "curlCode=0 EOF socketCookie=101")
            rows = self.report()
        self.assertGreater(rows[-1]["quality"]["reportSkipped"], 0)
        self.assertTrue(any(r["kind"] == "failure" for r in rows))
        self.assertEqual(rows[-2]["observed"], ["TransportEof"])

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
            assert any(r["kind"] == "latency" and r["kernelToRecvNs"] > 0 for r in rows)
            assert any(r["kind"] == "stages" and r["frameToFeederNs"] >= 0 for r in rows)
            assert rows[-2]["inferred"] == "PeerTlsShutdown"
            assert "IncompleteFrame" in rows[-2]["observed"]
            assert "private" not in path.read_text()
    else:
        unittest.main()
