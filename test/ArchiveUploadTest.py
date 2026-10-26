import base64
import hashlib
import http.server
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
import zipfile

from IntegrationTest import StorageHandler


class ArchiveHandler(StorageHandler):
    def verify_signature(self, payload):
        super().verify_signature(payload)
        name = urllib.parse.unquote(urllib.parse.urlsplit(self.path).path.rsplit('/', 1)[1])
        self.server.requests.append((self.command, name, hashlib.sha256(payload).hexdigest(), time.monotonic()))
        if self.server.requireEmpty and any(path.is_file() for path in self.server.output.rglob('*')):
            raise RuntimeError('Archive reached disk before upload retries were exhausted')
        if self.server.mode == 'fail':
            self.server.failures = 1


def main():
    runtime = Path(sys.argv[1]).resolve()
    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), ArchiveHandler)
    server.errors, server.objects, server.parts, server.requests = [], {}, {}, []
    server.failures, server.aborted = 0, 0
    server.reject_commit = server.stall_put = server.requireEmpty = False
    server.mode = 'ok'
    threading.Thread(target=server.serve_forever, daemon=True).start()
    endpoint = f'http://127.0.0.1:{server.server_address[1]}'
    try:
        with tempfile.TemporaryDirectory(prefix='BinanceArchiveUpload-') as temporary:
            root = Path(temporary)
            configPath = root / 'Config.json'
            envPath = root / 'Fixture.env'
            envPath.write_text('BACKBLAZE_ACCESS_KEY_ID=fixture-key\nBACKBLAZE_SECRET_ACCESS_KEY=fixture-secret\n', encoding='utf-8')

            def configure(name, **overrides):
                server.output = root / name
                cfg = {
                    'instruments': {'spot': ['btcusdt']},
                    'saveTarget': 'backblaze',
                    'envFile': str(envPath),
                    'savePath': str(server.output),
                    'showLogo': False,
                    'time': {'snapshotIntervalSeconds': 1},
                    'runtime': {'pinThreads': False, 'retryDelaySeconds': 0, 'retryIntervalSeconds': 1,
                                'archiveSegmentRecords': 100000, 'snapshotUrls': [endpoint, '', '']},
                    'blobConnParams': {'backblazeAccessKeyId': 'fixture-key', 'backblazeSecretAccessKey': 'fixture-secret',
                                       'backblazeBucketName': 'fixture-bucket', 'backblazeEndpointUrl': endpoint},
                }
                cfg['runtime'].update(overrides)
                configPath.write_text(json.dumps(cfg), encoding='utf-8')
                server.requests.clear()
                server.objects.clear()
                server.mode = 'ok'
                server.requireEmpty = True
                return server.output / 'spool'

            def run(mode, *args, expected=0):
                result = subprocess.run([str(runtime), mode, str(configPath), *map(str, args)], capture_output=True, text=True, timeout=40)
                assert result.returncode == expected, (result.returncode, result.stdout, result.stderr)
                assert not server.errors, server.errors
                return result

            def decode(name, payload):
                with zipfile.ZipFile(io.BytesIO(payload)) as archive:
                    assert archive.testzip() is None
                    assert archive.namelist() == [name.removesuffix('.zip') + '.json']
                    return json.loads(archive.read(archive.namelist()[0]))

            spool = configure('Success')
            run('--archive-backblaze')
            assert not list(spool.iterdir())
            assert not [path for path in server.output.rglob('*') if path.is_file()]
            archives = {name: data for name, data in server.objects.items() if name.endswith('.zip')}
            assert len(archives) == len(server.objects) == len(server.requests) == 2
            records = {'btcusdt': [], 'ethusdt': []}
            for name, payload in archives.items():
                match = re.fullmatch(r'binance_trade_stream_spot_(btcusdt|ethusdt)_\d{2}-\d{2}-\d{4}T\d{2}-\d{2}-\d{2}Z.zip', name)
                assert match, name
                values = decode(name, payload)
                assert all(value['_E'] == 1700000000123457 for value in values)
                records[match[1]].extend(value['value'] for value in values)
            assert all(sorted(values) == list(range(5)) for values in records.values())

            configure('Collision', archiveSegmentRecords=1)
            result = run('--archive-backblaze', expected=1)
            assert 'Archive filename collision' in result.stderr
            assert len(server.requests) == len(server.objects)
            assert all(len(decode(name, payload)) == 1 for name, payload in server.objects.items())

            configure('Rotation')
            run('--archive-backblaze', 'rotate')
            assert len(server.objects) == len(server.requests) == 4
            assert sum(len(decode(name, payload)) for name, payload in server.objects.items()) == 12

            for target in ('json', 'zip'):
                configure('Local' + target)
                cfg = json.loads(configPath.read_text())
                cfg['saveTarget'] = target
                configPath.write_text(json.dumps(cfg), encoding='utf-8')
                run('--archive-backblaze')
                files = [path for path in server.output.rglob('*') if path.is_file()]
                assert len(files) == 2 and not server.requests
                for path in files:
                    assert re.fullmatch(r'binance_trade_stream_spot_(btcusdt|ethusdt)_\d{2}-\d{2}-\d{4}T\d{2}-\d{2}-\d{2}Z\.' + target, path.name)
                    values = decode(path.name, path.read_bytes()) if target == 'zip' else json.loads(path.read_text())
                    assert [value['value'] for value in values] == list(range(5))

            configure('NoDestructorDump', archiveSegmentRecords=100000)
            run('--archive-backblaze', 'without-flush')
            assert not server.requests
            assert not [path for path in server.output.rglob('*') if path.is_file()]

            inputPath = root / 'Snapshot.json'
            inputPath.write_text('{"value":42}', encoding='utf-8')
            spool = configure('Retry')
            server.failures = 1
            run('--send-zipped', inputPath)
            assert len(server.requests) == 2
            assert server.requests[0][2] == server.requests[1][2]
            assert decode('Snapshot.zip', server.objects['Snapshot.zip']) == {'value': 42}
            assert not list(spool.iterdir())

            spool = configure('Fallback')
            server.mode = 'fail'
            run('--send-zipped', inputPath)
            assert len(server.requests) == 5 and not server.objects
            saved = (spool / 'Snapshot.zip').read_bytes()
            assert all(request[2] == hashlib.sha256(saved).hexdigest() for request in server.requests)
            assert decode('Snapshot.zip', saved) == {'value': 42}
            server.requireEmpty = False
            run('--send-zipped', inputPath, expected=1)
            assert (spool / 'Snapshot.zip').read_bytes() == saved
            server.mode = 'ok'
            server.requests.clear()
            started = time.monotonic()
            run('--emergency', 1600)
            assert server.requests[0][3] - started >= 0.9
            assert server.objects['Snapshot.zip'] == saved
            assert not list(spool.iterdir())
            assert not [path for path in server.output.rglob('*') if path.is_file()]

            spool = configure('StreamFallback')
            server.mode = 'fail'
            server.requireEmpty = False
            run('--archive-backblaze')
            assert len(list(spool.glob('*.zip'))) == 2
            assert len(list(spool.iterdir())) == 2
            assert len(server.requests) == 10 and not server.objects
            savedArchives = {path.name: path.read_bytes() for path in spool.glob('*.zip')}
            server.mode = 'fail'
            run('--emergency', 1600)
            assert len(list(spool.glob('*.zip'))) == 2
            assert not server.objects
            server.mode = 'ok'
            run('--emergency', 1600)
            assert not list(spool.iterdir())
            assert server.objects == savedArchives

            spool = configure('OldZip')
            spool.mkdir(parents=True)
            oldName = 'binance_trade_stream_spot_btcusdt_26-10-2026T15-02-07Z_0fab1a97245a8486_w0_p0.zip'
            (spool / oldName).write_bytes(saved)
            server.requireEmpty = False
            run('--emergency', 1600)
            assert server.objects == {oldName: saved}
            assert not list(spool.iterdir())

            spool = configure('Budget', maxSpoolBytes=64 * 1024 * 1024)
            spool.mkdir(parents=True)
            with (spool / 'Existing.part').open('wb') as file:
                file.truncate(64 * 1024 * 1024)
            server.requireEmpty = False
            server.mode = 'fail'
            result = run('--send-zipped', inputPath, expected=1)
            assert 'Spool byte budget exhausted' in result.stderr
            assert not list(spool.glob('*.zip'))
            assert (spool / 'Existing.part').stat().st_size == 64 * 1024 * 1024

            spool = configure('Snapshot')
            run('--snapshot-backblaze')
            assert len(server.objects) >= 1
            assert not list(spool.iterdir())
            for name, payload in server.objects.items():
                value = decode(name, payload)
                assert value['lastUpdateId'] == 123 and value['_rc'] >= value['_rq']

            spool = configure('SnapshotFailure')
            server.mode = 'fail'
            run('--snapshot-backblaze')
            assert len(server.requests) == 5
            assert len(list(spool.glob('*.zip'))) == 1

            spool = configure('Multipart')
            inputPath = root / 'Large.json'
            data = {'payload': base64.b64encode(os.urandom(9 * 1024 * 1024)).decode()}
            inputPath.write_text(json.dumps(data), encoding='utf-8')
            run('--send-zipped', inputPath)
            assert len(server.objects['Large.zip']) > 8 * 1024 * 1024
            assert decode('Large.zip', server.objects['Large.zip']) == data
            assert not list(spool.iterdir())
            assert [request[0] for request in server.requests] == ['POST', 'PUT', 'PUT', 'POST']

            spool = configure('MultipartFailure')
            server.reject_commit = True
            run('--send-zipped', inputPath)
            assert server.aborted == 5 and not server.objects
            assert decode('Large.zip', (spool / 'Large.zip').read_bytes()) == data
            server.reject_commit = False
            server.requireEmpty = False
            run('--emergency', 1600)
            assert decode('Large.zip', server.objects['Large.zip']) == data
            assert not list(spool.iterdir())

            configure('StoppedEmergency', retryIntervalSeconds=3600)
            run('--emergency', 100)
            assert not server.requests
            print('Plain archive names, collision, rotation, local output, RAM ZIP, retry, fallback, recovery, snapshots, multipart, budget and no-dump checks passed')
    finally:
        server.shutdown()
        server.server_close()


if __name__ == '__main__':
    main()
