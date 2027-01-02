import collections
import io
import json
import pathlib
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
import zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


if not __debug__:
    sys.exit("Run this test with Python assertions enabled")


requests = collections.Counter()
uploads = {}
cancelled = set()
completed = set()
snapshots = set()
errors = []
checkpoints = []
retry = {}


class Loopback(ThreadingHTTPServer):
    def handle_error(self, request, client_address):
        error = sys.exc_info()[1]
        if isinstance(error, ConnectionResetError) and getattr(request, "serverName", "") == "wrong.example.invalid":
            return
        errors.append(str(error))
        super().handle_error(request, client_address)


def readArchive(data, name):
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        assert archive.namelist() == [name + ".json"]
        return json.loads(archive.read(name + ".json"))


class Server(BaseHTTPRequestHandler):
    def respond(self, status, body=b"", etag=None):
        self.send_response(status)
        if etag:
            self.send_header("ETag", etag)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def handleRequest(self):
        assert self.client_address[0] == "127.0.0.2"
        parsed = urllib.parse.urlsplit(self.path)
        host = self.headers["Host"]
        assert host == self.connection.serverName
        if self.command == "GET":
            if host == "api.binance.com" and self.path == "/api/v3/depth?symbol=ETHUSDT&limit=5000":
                requests["limited"] += 1
                self.send_response(429)
                self.send_header("Retry-After", "90")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            if host == "api.binance.com" and self.path == "/api/v3/depth?symbol=SOLUSDT&limit=5000":
                requests["malformed"] += 1
                return self.respond(200, b'{"lastUpdateId":124,"bids":[["10"]],"asks":[]}')
            assert (host, self.path) in {
                ("api.binance.com", "/api/v3/depth?symbol=BTCUSDT&limit=5000"),
                ("fapi.binance.com", "/fapi/v1/depth?symbol=BTCUSDT&limit=1000"),
            }
            snapshots.add(host)
            if cloud:
                checkpoints.append(time.time_ns())
            time.sleep(0.05)
            update = 16000 if cloud else 123
            return self.respond(200, json.dumps(dict(lastUpdateId=update, bids=[], asks=[])).encode())
        assert host == "s3.us-west-001.backblazeb2.com"
        assert self.headers["Authorization"].startswith("AWS4-HMAC-SHA256 Credential=dummy/")
        assert "/us-west-001/s3/aws4_request" in self.headers["Authorization"]
        assert self.headers["x-amz-date"]
        assert parsed.path.startswith("/test/") and parsed.path.endswith(".zip")
        name = parsed.path[len("/test/"):-4]
        body = self.rfile.read(int(self.headers.get("Content-Length", "0")))
        if not parsed.query:
            assert self.command == "PUT"
            requests[name] += 1
            if cloud:
                assert name.startswith("binance_") and "/" not in name and name not in uploads
                if not retry and not name.startswith("binance_depth_snapshot_"):
                    retry[name] = body
                    checkpoints.append(time.time_ns())
                    return self.respond(503)
                if name in retry:
                    assert body == retry[name]
                uploads[name] = body
                self.respond(200)
                if name in retry or name.startswith("binance_depth_snapshot_"):
                    checkpoints.append(time.time_ns())
                return
            if name == "retry" and requests[name] <= 10:
                return self.respond(503)
            if name == "success":
                time.sleep(0.1)
            uploads[name] = readArchive(body, name)
            return self.respond(200)
        args = urllib.parse.parse_qs(parsed.query, keep_blank_values=True)
        if "uploads" in args:
            assert self.command == "POST"
            return self.respond(200, b"<UploadId>x+7&amp;y</UploadId>")
        assert args["uploadId"] == ["x+7&y"]
        if self.command == "DELETE":
            cancelled.add(name)
            return self.respond(204)
        if self.command == "PUT":
            part = int(args["partNumber"][0])
            assert part in (1, 2)
            assert body == b"x" * ((8 << 20) if part == 1 else 76543)
            return self.respond(200, etag=None if name == "etag" else f'"part-{part}"')
        assert self.command == "POST"
        assert body.count(b"<Part>") == 2
        for part in (1, 2):
            assert f"<ETag>&quot;part-{part}&quot;</ETag>".encode() in body
        if name == "commit":
            return self.respond(200, b"<Error><Code>InvalidPart</Code></Error>")
        completed.add(name)
        return self.respond(200, b"<CompleteMultipartUploadResult/>")

    do_PUT = do_GET = do_DELETE = do_POST = handleRequest

    def log_message(self, *args):
        pass


def verifyCloud(directory, start, end, log):
    from ZipPipelineTest import verify
    assert not list(directory.iterdir())
    assert len(snapshots) == 2 and len(checkpoints) == 6 and len(retry) == 1
    assert len(requests) == len(uploads) and requests[next(iter(retry))] == 2
    assert sum(requests.values()) == len(uploads) + 1
    for name, body in uploads.items():
        (directory / (name + ".zip")).write_bytes(body)
    assert len(list(directory.glob("binance_depth_snapshot_*.zip"))) == 2
    for market, first in (("SPOT", 16001), ("USD_M_FUTURES", 16000)):
        assert f"Snapshot bridge {market} btcusdt U={first} u={first}" in log
    streams = verify(directory, start, end, True)
    for records in streams.values():
        assert records[1][2].rx < min(checkpoints) <= max(checkpoints) < records[len(records)][2].rx
    print("Both REST bridges and the byte-identical retry completed during all four WSS streams")


binary, cert, key, *mode = sys.argv[1:]
assert mode in ([], ["cloud"])
cloud = mode == ["cloud"]
tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
tls.load_cert_chain(cert, key)
tls.sni_callback = lambda connection, host, context: setattr(connection, "serverName", host)
with Loopback(("127.0.0.1", 0), Server) as server, tempfile.TemporaryDirectory() as folder:
    server.socket = tls.wrap_socket(server.socket, server_side=True)
    worker = threading.Thread(target=server.serve_forever, daemon=True)
    worker.start()
    if cloud:
        start = time.time_ns()
        result = subprocess.run([binary, "cloud", str(server.server_port)], cwd=folder, timeout=45,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        end = time.time_ns()
        print(result.stdout)
        result.check_returncode()
    else:
        subprocess.run([binary, str(server.server_port), folder], check=True, timeout=45)
    server.shutdown()
    worker.join()
    assert not errors
    directory = pathlib.Path(folder)
    if cloud:
        verifyCloud(directory, start, end, result.stdout)
        sys.exit(0)
    assert (directory / "local.json").read_bytes() == b"[1,2,3]"
    assert (directory / "stale.json.part").read_bytes() == b"keep"
    assert readArchive((directory / "local.zip").read_bytes(), "local") == [1, 2, 3]
    batches = [json.loads(path.read_text()) for path in directory.glob("binance_trade_stream_spot_btcusdt_*.json")]
    assert sorted(batches, key=lambda records: records[0]["_E"]) == [
        [{"stream": "btcusdt@trade", "data": {"s": "BTCUSDT", "t": trade}, "_E": stamp}]
        for trade, stamp in [(101, 17), (102, 19)]
    ]
    assert requests["retry"] == 11 and uploads.pop("retry") == [8]
    assert requests["success"] == 1 and uploads.pop("success") == [7]
    assert len(uploads) == 1
    archive, = uploads
    assert archive.startswith("binance_trade_stream_spot_btcusdt_")
    assert uploads[archive] == [{"stream": "btcusdt@trade", "data": {"s": "BTCUSDT", "t": 123}, "_E": 42}]
    assert cancelled == {"etag", "commit"} and completed == {"multi"}
    assert len(snapshots) == 2
    assert requests["limited"] == requests["malformed"] == 1
    files = list(directory.glob("binance_depth_snapshot*.json"))
    assert len(files) == 2
    for path in files:
        item = json.loads(path.read_text())
        assert item["lastUpdateId"] == 123 and 0 < item["_rq"] <= item["_rc"]
    print("Verified TLS, source, REST times, ZIP64, S3 requests, multipart abort and retries on loopback")
