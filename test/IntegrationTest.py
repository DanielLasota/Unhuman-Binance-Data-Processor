import argparse
import base64
import hashlib
import hmac
import http.server
import io
import json
import os
from pathlib import Path
import socketserver
import ssl
import struct
import subprocess
import tempfile
import threading
import time
import urllib.parse
import zipfile


def frame(payload, opcode=1, fin=True):
    if isinstance(payload, str):
        payload = payload.encode()
    header = bytes([(128 if fin else 0) | opcode])
    length = len(payload)
    if length < 126:
        header += bytes([length])
    elif length < 65536:
        header += b'\x7e' + struct.pack('!H', length)
    else:
        header += b'\x7f' + struct.pack('!Q', length)
    return header + payload


def read_exact(connection, length):
    data = b''
    while len(data) < length:
        chunk = connection.recv(length - len(data))
        if not chunk:
            raise EOFError()
        data += chunk
    return data


class WebSocketHandler(socketserver.BaseRequestHandler):
    def handle(self):
        connection = self.request
        connection.settimeout(8)
        try:
            request = b''
            while b'\r\n\r\n' not in request:
                request += connection.recv(4096)
                if len(request) > 16384:
                    raise RuntimeError('oversized fixture request')
            lines = request.decode().split('\r\n')
            path = lines[0].split()[1]
            headers = dict(line.split(': ', 1) for line in lines[1:] if ': ' in line)
            accept = base64.b64encode(hashlib.sha1((headers['Sec-WebSocket-Key'] + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest()).decode()
            if path == '/bad-accept':
                accept = 'incorrect'
            response = f'HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: {accept}\r\n\r\n'.encode()
            connection.sendall(response[:13])
            connection.sendall(response[13:])
            if path.startswith('/notify/'):
                lane = int(path.rsplit('/', 1)[1])
                with self.server.connectionLock:
                    attempt = self.server.connections.get(lane, 0) + 1
                    self.server.connections[lane] = attempt
                suffix = '@trade' if lane == 0 else '@depth@100ms'
                payload = json.dumps({'stream': 'btcusdt' + suffix, 'data': {'s': 'BTCUSDT', 't': attempt}}, separators=(',', ':'))
                connection.sendall(frame('{"result":null,"id":1}') + frame(payload))
                if attempt == 1:
                    notification = '{"e":"serverShutdown"}' if lane == 0 else '{"code":2,"msg":"fixture rejection"}'
                    connection.sendall(frame(notification))
                while connection.recv(4096):
                    pass
                return
            if path.startswith('/rotate/'):
                lane = int(path.rsplit('/', 1)[1])
                with self.server.connectionLock:
                    self.server.rotationConnections[lane] = self.server.rotationConnections.get(lane, 0) + 1
                suffix = '@trade' if lane == 0 else '@depth@100ms'
                previous = None
                while True:
                    tick = int(time.monotonic() * 20)
                    if tick != previous:
                        payload = json.dumps({'stream': 'btcusdt' + suffix, 'data': {'E': tick * 50, 's': 'BTCUSDT', 't': tick}}, separators=(',', ':'))
                        connection.sendall(frame(payload))
                        previous = tick
                    time.sleep(0.002)
            if path.startswith('/lane/'):
                lane = int(path.rsplit('/', 1)[1])
                pair = 'btcusd_perp' if lane % 3 == 2 else 'btcusdt'
                suffix = '@trade' if lane < 3 else '@depth@100ms'
                for index in range(100):
                    data = {'e': 'trade' if lane < 3 else 'depthUpdate', 'E': 1000000 + index, 's': pair.upper(), 't': index, 'U': index, 'u': index, 'pu': index - 1, 'b': [], 'a': []}
                    if index == 99:
                        data['large'] = 'x' * 300000
                    payload = json.dumps({'stream': pair + suffix, 'data': data}, separators=(',', ':')).encode()
                    if index % 10 == 0:
                        middle = len(payload) // 2
                        connection.sendall(frame(payload[:middle], fin=False) + frame(b'probe', 9) + frame(payload[middle:], 0))
                    else:
                        connection.sendall(frame(payload))
                while connection.recv(4096):
                    pass
                return
            invalid = {
                '/masked': b'\x81\x81abcdx',
                '/rsv': b'\xc1\x01x',
                '/continuation': frame(b'x', 0),
                '/fragmented-ping': frame(b'x', 9, False),
                '/noncanonical': b'\x81\x7e\x00\x01x',
                '/oversize': b'\x81\x7f' + struct.pack('!Q', 2 * 1024 * 1024),
                '/utf8': frame(b'\xc0\x80'),
                '/bad-close': frame(b'\x03\xed', 8),
                '/double-fragment': frame(b'x', fin=False) + frame(b'y'),
            }
            if path in invalid:
                connection.sendall(invalid[path])
                return
            if path == '/bad-accept':
                return
            data = frame('hello ', fin=False) + frame(b'probe', 9) + frame('fragmented ', 0, False) + frame('world', 0) + frame('x' * 70000) + frame(b'\x03\xe8', 8)
            for chunk in [data[:1], data[1:3], data[3:27], data[27:65540], data[65540:]]:
                connection.sendall(chunk)
            saw_pong = False
            saw_close = False
            while not saw_close:
                header = read_exact(connection, 2)
                if not header[1] & 128:
                    raise RuntimeError('client frame is not masked')
                length = header[1] & 127
                mask = read_exact(connection, 4)
                payload = read_exact(connection, length)
                payload = bytes(value ^ mask[index % 4] for index, value in enumerate(payload))
                opcode = header[0] & 15
                if opcode == 10:
                    if payload != b'probe':
                        raise RuntimeError('invalid pong payload')
                    saw_pong = True
                if opcode == 8:
                    saw_close = True
            if not saw_pong:
                raise RuntimeError('missing pong')
            self.server.pongs += 1
        except (ConnectionError, EOFError, TimeoutError, ssl.SSLError):
            pass
        except Exception as error:
            self.server.errors.append(str(error))


class WebSocketServer(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True

    def __init__(self, context):
        self.context = context
        self.errors = []
        self.pongs = 0
        self.connections = {}
        self.rotationConnections = {}
        self.connectionLock = threading.Lock()
        super().__init__(('127.0.0.1', 0), WebSocketHandler)

    def get_request(self):
        connection, address = super().get_request()
        if self.context:
            connection = self.context.wrap_socket(connection, server_side=True)
        return connection, address


class StorageHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def handle(self):
        try:
            super().handle()
        except ConnectionError:
            pass

    def log_message(self, *args):
        pass

    def reply(self, code, body=b'', headers=None):
        self.send_response(code)
        self.send_header('Content-Length', str(len(body)))
        for key, value in (headers or {}).items():
            self.send_header(key, value)
        self.end_headers()
        self.wfile.write(body)

    def verify_signature(self, payload):
        authorization = self.headers['Authorization']
        parts = dict(item.strip().split('=', 1) for item in authorization.split(' ', 1)[1].split(','))
        credential, scope = parts['Credential'].split('/', 1)
        if credential != 'fixture-key':
            raise RuntimeError('unexpected fixture credential')
        parsed = urllib.parse.urlsplit(self.path)
        query = '&'.join(f'{urllib.parse.quote(key, safe="-_.~")}={urllib.parse.quote(value, safe="-_.~")}' for key, value in sorted(urllib.parse.parse_qsl(parsed.query, keep_blank_values=True)))
        canonical_headers = ''.join(f'{key}:{" ".join(self.headers[key].split())}\n' for key in parts['SignedHeaders'].split(';'))
        payload_hash = hashlib.sha256(payload).hexdigest()
        if self.headers['x-amz-content-sha256'] != payload_hash:
            raise RuntimeError('incorrect payload hash')
        canonical = '\n'.join([self.command, parsed.path, query, canonical_headers, parts['SignedHeaders'], payload_hash])
        to_sign = '\n'.join(['AWS4-HMAC-SHA256', self.headers['x-amz-date'], scope, hashlib.sha256(canonical.encode()).hexdigest()])
        key = b'AWS4fixture-secret'
        for value in scope.split('/'):
            key = hmac.new(key, value.encode(), hashlib.sha256).digest()
        expected = hmac.new(key, to_sign.encode(), hashlib.sha256).hexdigest()
        if not hmac.compare_digest(expected, parts['Signature']):
            raise RuntimeError('incorrect SigV4 signature')

    def do_GET(self):
        self.reply(200, b'{"lastUpdateId":123,"bids":[["10","2"]],"asks":[["11","3"]]}')

    def do_PUT(self):
        self.handle_storage()

    def do_POST(self):
        self.handle_storage()

    def do_DELETE(self):
        self.handle_storage()

    def handle_storage(self):
        payload = self.rfile.read(int(self.headers.get('Content-Length', 0)))
        try:
            self.verify_signature(payload)
            parsed = urllib.parse.urlsplit(self.path)
            query = urllib.parse.parse_qs(parsed.query, keep_blank_values=True)
            name = urllib.parse.unquote(parsed.path.rsplit('/', 1)[1])
            if self.server.failures:
                self.server.failures -= 1
                self.reply(503)
                return
            if self.server.stall_put and self.command == 'PUT':
                time.sleep(2)
            if self.command == 'POST' and 'uploads' in query:
                self.server.parts = {}
                self.reply(200, b'<InitiateMultipartUploadResult><UploadId>fixture+upload/1</UploadId></InitiateMultipartUploadResult>')
            elif self.command == 'PUT' and 'partNumber' in query:
                index = int(query['partNumber'][0])
                self.server.parts[index] = payload
                self.reply(200, headers={'ETag': '"' + hashlib.md5(payload).hexdigest() + '"'})
            elif self.command == 'POST' and 'uploadId' in query:
                if self.server.reject_commit:
                    self.reply(200, b'<Error><Code>InternalError</Code></Error>')
                    return
                self.server.objects[name] = b''.join(value for _, value in sorted(self.server.parts.items()))
                self.reply(200, b'<CompleteMultipartUploadResult><ETag>done</ETag></CompleteMultipartUploadResult>')
            elif self.command == 'DELETE':
                self.server.aborted += 1
                self.reply(204)
            else:
                self.server.objects[name] = payload
                self.reply(200)
        except ConnectionError:
            pass
        except Exception as error:
            self.server.errors.append(str(error))
            self.reply(403)


def run(command, expected=0, env=None):
    result = subprocess.run([str(arg) for arg in command], capture_output=True, text=True, timeout=45, env=env)
    if (result.returncode == 0) != (expected == 0):
        raise RuntimeError(f'Unexpected exit {result.returncode}: {command}\n{result.stdout}\n{result.stderr}')
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--application', required=True)
    parser.add_argument('--runtime', required=True)
    parser.add_argument('--openssl', required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='BinanceIntegration-') as temporary:
        root = Path(temporary)
        key = root / 'Key.pem'
        cert = root / 'Certificate.pem'
        run([args.openssl, 'req', '-x509', '-newkey', 'rsa:2048', '-noenc', '-keyout', key, '-out', cert, '-days', '1', '-subj', '/CN=localhost', '-addext', 'subjectAltName=DNS:localhost,IP:127.0.0.1'])
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(cert, key)
        websocket = WebSocketServer(context)
        storage = http.server.ThreadingHTTPServer(('127.0.0.1', 0), StorageHandler)
        storage.errors, storage.objects, storage.parts = [], {}, {}
        storage.failures, storage.aborted = 0, 0
        storage.reject_commit = False
        storage.stall_put = False
        for server in (websocket, storage):
            threading.Thread(target=server.serve_forever, daemon=True).start()
        ws_url = f'wss://127.0.0.1:{websocket.server_address[1]}'
        http_url = f'http://127.0.0.1:{storage.server_address[1]}'
        try:
            run([args.runtime, '--websocket', ws_url + '/valid', cert])
            run([args.runtime, '--websocket', ws_url + '/valid'], expected=1)
            for path in ['bad-accept', 'masked', 'rsv', 'continuation', 'fragmented-ping', 'noncanonical', 'oversize', 'utf8', 'bad-close', 'double-fragment']:
                run([args.runtime, '--websocket', ws_url + '/' + path, cert], expected=1)
            writer_dir = root / 'Writer'
            run([args.runtime, '--writer', writer_dir])
            assert json.loads((writer_dir / 'sample.json').read_text()) == [{'value': 1}]
            with zipfile.ZipFile(writer_dir / 'sample.zip') as archive:
                assert archive.testzip() is None
                assert archive.namelist() == ['sample.json']
                assert json.loads(archive.read('sample.json')) == [{'value': 1}]
                assert archive.getinfo('sample.json').compress_type == zipfile.ZIP_DEFLATED
            large = root / 'Multipart.zip'
            large.write_bytes(os.urandom(9 * 1024 * 1024 + 137))
            run([args.runtime, '--upload', large, http_url])
            assert storage.objects['Multipart.zip'] == large.read_bytes()
            assert len(storage.parts) == 2
            storage.reject_commit = True
            run([args.runtime, '--upload', large, http_url], expected=1)
            assert storage.aborted == 1
            storage.reject_commit = False
            storage.stall_put = True
            start = time.monotonic()
            run([args.runtime, '--upload-cancel', large, http_url], expected=1)
            assert time.monotonic() - start < 5
            storage.stall_put = False
            for target in ('json', 'zip', 'backblaze'):
                output = root / target
                cfg = {
                    'instruments': {'spot': ['btcusdt'], 'usdMFutures': ['btcusdt'], 'coinMFutures': ['btcusd_perp']},
                    'time': {'fileDurationSeconds': 1, 'snapshotIntervalSeconds': 1, 'wsLifetimeSeconds': 3600},
                    'saveTarget': target,
                    'savePath': str(output),
                    'showLogo': False,
                    'runtime': {'pinThreads': False, 'srbCapacityBytes': 16 * 1024 * 1024, 'retryDelaySeconds': 0, 'retryIntervalSeconds': 1, 'caFile': str(cert), 'archiveSegmentRecords': 100000, 'streamUrls': [ws_url + f'/lane/{i}' for i in range(6)], 'snapshotUrls': [http_url + '/snapshot'] * 3},
                }
                environment = os.environ.copy()
                if target == 'backblaze':
                    cfg['blobConnParams'] = {'backblazeEndpointUrl': http_url, 'backblazeBucketName': 'fixture-bucket'}
                    environment.update(BACKBLAZE_ACCESS_KEY_ID='fixture-key', BACKBLAZE_SECRET_ACCESS_KEY='fixture-secret')
                    storage.failures = 1
                config = root / (target + '.json')
                config.write_text(json.dumps(cfg))
                result = run([args.application, '--config', config, '--run-for', '3'], env=environment)
                status = json.loads(result.stdout.strip().splitlines()[-1])
                assert status['received'] == 600 and status['accepted'] == 600 and status['overruns'] == 0, status
                records = []
                snapshots = []
                if target == 'backblaze':
                    run([args.runtime, '--flush-spool', output, http_url])
                    files = [(name, content) for name, content in storage.objects.items() if name != 'Multipart.zip']
                    assert all(name.endswith('.zip') for name, _ in files)
                    assert not list((output / 'spool').glob('*.zip'))
                else:
                    files = [(path.name, path.read_bytes()) for path in output.glob('*.' + target)]
                for name, content in files:
                    if name.endswith('.zip'):
                        with zipfile.ZipFile(io.BytesIO(content)) as archive:
                            assert archive.testzip() is None
                            content = archive.read(archive.namelist()[0])
                    value = json.loads(content)
                    if isinstance(value, list):
                        records.extend(value)
                    else:
                        snapshots.append(value)
                assert len(records) == 600, (target, len(records))
                assert snapshots and all('_rq' in record and '_rc' in record for record in snapshots)
                assert all('_E' in record and isinstance(record['_E'], int) for record in records)
                assert sum('large' in record['data'] for record in records) == 6
                assert not list(output.rglob('*.part'))
                print(f'{target}: 600 records, six WSS lanes, fragments, large messages, snapshots and clean shutdown verified')
            cfg = {
                'instruments': {'spot': ['btcusdt']},
                'saveTarget': 'json', 'savePath': str(root / 'Reconnect'), 'showLogo': False,
                'runtime': {'pinThreads': False, 'snapshots': False, 'retryDelaySeconds': 0, 'caFile': str(cert),
                            'streamUrls': [ws_url + '/notify/0', '', '', ws_url + '/notify/3', '', '']},
            }
            config = root / 'Reconnect.json'
            config.write_text(json.dumps(cfg))
            result = run([args.application, '--config', config, '--run-for', '3'])
            status = json.loads(result.stdout.strip().splitlines()[-1])
            assert websocket.connections == {0: 2, 3: 2}, websocket.connections
            assert status['received'] == status['accepted'] == 4 and status['overruns'] == 0, status
            records = [item for path in (root / 'Reconnect').glob('*.json') for item in json.loads(path.read_text())]
            assert len(records) == 4 and sorted(item['data']['t'] for item in records) == [1, 1, 2, 2]
            print('Subscription replies ignored; serverShutdown and rejection trigger reconnects through the collector')
            cfg['savePath'] = str(root / 'Rotation')
            cfg['time'] = {'wsLifetimeSeconds': 1, 'fileDurationSeconds': 60}
            cfg['runtime']['streamUrls'] = [ws_url + '/rotate/0', '', '', ws_url + '/rotate/3', '', '']
            config = root / 'Rotation.json'
            config.write_text(json.dumps(cfg))
            result = run([args.application, '--config', config, '--run-for', '5'])
            status = json.loads(result.stdout.strip().splitlines()[-1])
            assert status['accepted'] > 0 and status['overruns'] == 0, status
            output = root / 'Rotation'
            records = [item for path in output.glob('*.json') for item in json.loads(path.read_text())]
            assert len(records) == status['accepted']
            for lane, suffix in ((0, '@trade'), (3, '@depth@100ms')):
                assert websocket.rotationConnections.get(lane, 0) >= 3, websocket.rotationConnections
                events = [json.loads(line) for line in (output / f'continuity_lane_{lane}.jsonl').read_text().splitlines()]
                assert sum(event['event'] == 'rotation_committed' for event in events) >= 2, events
                assert all(event['event'] == 'rotation_committed' for event in events), events
                ids = [item['data']['t'] for item in records if item['stream'] == 'btcusdt' + suffix]
                assert len(ids) > 20 and ids == sorted(set(ids)), ids
            print('Repeated trade/depth rotations reuse boolean CID and archive ordered records without duplicates')
            assert websocket.pongs >= 1
            assert not websocket.errors, websocket.errors
            assert not storage.errors, storage.errors
            print('WSS protocol/certificate checks, ZIP64, SigV4, multipart and upload retry passed, including repeated TQ/DDQ rotations')
        finally:
            for server in (websocket, storage):
                server.shutdown()
                server.server_close()


if __name__ == '__main__':
    main()
