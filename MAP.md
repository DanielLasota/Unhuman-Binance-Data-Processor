# Project map

This repository saves Binance market data to JSON, ZIP or Backblaze. Instruments are fixed at startup; listener functionality belongs in a separate repository. Working rules are in [AGENTS.md](AGENTS.md), and setup commands are in [README.md](README.md).

## Modules

Data flow: `Client -> SRB -> QueueFeeder -> TradeQueue/DepthQueue -> DataCollector -> DataWriter`.

| Path | Responsibility |
| --- | --- |
| `bin/Main.cpp` | Required JSON path argument, compiler information, signals and application lifetime |
| `bin/winCfg.json`, `bin/LinuxCfg.json` | Explicit platform configurations selected by the caller |
| `data_sink/DataSinkFacade.*` | `BinanceDataSink`, pool and service ownership, worker startup, shutdown and failure propagation |
| `core/StreamSrv.*` | Controllers for configured streams, client rotation, reconnects and queue switching |
| `core/Client.*`, `core/WebSocket.*` | Pinned receive threads, WebSocket protocol handling, receive timestamps and server replies |
| `core/Network.*` | curl TCP/TLS, HTTP and signing helpers |
| `core/SRB.*`, `core/SrbPool.hpp` | Preallocated byte rings and their owning map; market/stream indexing through `apSrbIdx` |
| `core/QueuePool.hpp` | Owning `qLookup` map of configured TradeQueue/DepthQueue variants |
| `core/QueueFeeder.*` | Round-robin SRB draining, timestamp conversion and forwarding into queue filters |
| `core/TradeQueue.*`, `core/DepthQueue.*`, `core/QMsg.hpp` | Python-compatible filters, switching predicates and owned accepted messages |
| `core/DataCollector.*` | Periodic queue draining, JSON grouping and direct writer calls |
| `core/DataWriter.*`, `core/ZipWriter.*` | JSON/ZIP output, RAM compression, upload retries and emergency fallback |
| `cloud_storage_clients/S3Client.*` | Signed single/multipart uploads and abort handling |
| `core/SnapshotSrv.*`, `core/URLFactory.*` | REST snapshots, stream URLs and snapshot timestamps |
| `core/EmergencySender.*` | Recovery of completed spool ZIPs and deletion after successful upload |
| `enums/DataSinkCfg.*`, `enums/sCfg.hpp`, `enums/TimeCfg.hpp` | Configuration loading, validation, display and settings |
| `enums/InstrumentMatrix.hpp`, `enums/BlobConnParams.*` | Per-market instruments and credential loading |
| `utils/FileUtils.*`, `utils/Runtime.*`, `utils/TimeUtils.hpp` | Archive names, JSON/timestamp helpers, affinity, failure state and `getUtcIsoTs` |
| `test/test/` | Regression cases, support header and manual SRB test |
| `test/benchmark/` | Standalone SRB and Client benchmarks |
| `CMakeLists.txt`, `cmake/Dependencies.cmake`, `cmake/Tests.cmake` | Targets, pinned dependencies and test registration |
| `.run/`, `.clang-format`, `.editorconfig` | Shared CLion run configurations and formatting settings |

## Runtime contracts

- `BinanceDataSink` owns both pools. Only configured market/stream entries allocate rings and queues or start clients. Each market groups `pairs` and `streamTypes`; omitted stream types select Depth and Trade, while empty pairs or stream types disable that market.
- Each ring has one consumer, QueueFeeder. During rotation, old/new client threads share its producer endpoint under a controller-owned mutex. SRB publishes with release/acquire ordering and releases space only after copying into consumer-owned memory.
- Receive threads busy-poll. WebSocket samples epoch nanoseconds after a successful nonempty TLS read, before parsing and producer locking. Messages completed by that read share the timestamp. QueueFeeder converts it to Spot microseconds or Futures milliseconds and transfers at most 64 records per queue per pass.
- Rotation changes the queue strategy directly and waits for atomic `didWsSwitch`. A global overlap lock allows one rotating stream at a time; overlap has no deadline. Reconnect preserves CID and queue state. Boolean CIDs are reused, and switching does not wait for pending ring records to drain.
- DataCollector waits `fileDurationSeconds`, takes each queue's current count, drains that many messages, groups JSON arrays by market/stream/pair and writes sequentially. The next interval begins after writing. There is no additional archive worker or size/record rotation. Queue operations share their mutex; file/network I/O occurs outside it.
- `requestStop()` signals the shared flag. `stop()` joins StreamService, SnapshotSrv and QueueFeeder, then signals `collectorStopFlag` for the final queue drain and joins DataCollector and EmergencySender. Worker failures are captured and rethrown; a failed worker cannot guarantee a complete drain.
- Snapshots run only when enabled and a Depth stream exists. REST URLs uppercase a local symbol copy; configured pairs and WebSocket names stay lowercase. Snapshots retain epoch-millisecond `_rq`/`_rc` fields.
- Backblaze uploads completed RAM ZIPs, retrying up to five times before writing the emergency spool. EmergencySender removes a spool ZIP only after successful upload. Primary uploads can delay shutdown; accepted queues and collection buffers have no configured byte budget. RAM acceptance does not imply durable storage.
- Archive basenames end in the Python UTC timestamp. Same-second filename reuse within a collector fails explicitly. Ingress exhaustion and filesystem errors also fail explicitly.
- Queue registries allow `clearInstances()` while objects exist; destructors unregister their own address. `TradeQueue(market)` retains its no-op `updatePairsN`; `DepthQueue(market, pairsN)` retains its comparison-window pair count. Neither queue owns an SRB.

## Configuration

`Main.cpp` requires exactly one JSON path argument. CLion runs the application in Release from `bin/` with `winCfg.json`; relative output paths use the working directory. `DataSinkCfg::sourcePath` records the absolute input path as display metadata.

The case-sensitive `sCfg` object requires `srbCapacityBytes`, `connTimeOutS`, `uploadRetryIntervalS`, `emergencyRetryIntervalS`, `downstreamCpu` and six `ingressCpus` values. The latter maps to C++ `cliCpus`: Spot/USD-M/COIN-M trades, then their depth streams. CPU pinning is unconditional; mappings come from the selected JSON. Programmatic callers must supply these settings too.

`blobConnParamsEnv` is resolved relative to the JSON directory. BlobConnParams owns file/environment parsing: explicit JSON endpoint/bucket values override file values, and process variables fill missing fields. Configuration output omits credentials.

## Build and verification

Use Intel oneAPI and C++26 with Debug and Release profiles. Build commands are in [README.md](README.md#build). Project Release options include `/O3 /QxHost` on Windows; both profiles retain precise floating-point behavior and disabled automatic streaming stores. `.run/TradeQueueTest.run.xml` builds and runs TradeQueueTest in Debug without arguments; application and benchmark configurations select Release.

With `BUILD_TESTING=ON`, available targets are `URLFactoryTest`, `TradeQueueTest`, `DepthQueueTest`, `SrbManualTest`, `SrbBenchmark` and `ClientBenchmark`. Running the queue executables without arguments covers all 17 trade and 26 depth cases. The current CMake registration regex matches only single-line declarations (10 trade and 11 depth cases), so CTest alone does not cover the full queue suites. Assertions remain enabled in Release. Build the selected targets before invoking CTest; CTest does not compile them.

`cmake/Tests.cmake` skips its legacy runtime/integration block because `core/ArchiveSegmentStore.cpp` is absent. Some sources referenced by that block are also absent. The available queue/URL/SRB tests do not establish end-to-end persistence, cloud permissions or live rotation correctness.

For example, after configuring and building the corresponding targets, run `ctest --test-dir build/cli -C Debug -R '^(URLFactoryTest|TestTradeQueue::.*|TestDepthQueue::.*|srbManualTest)$' --output-on-failure --no-tests=error`; use `-C Release` for the other profile. Native CLion builds use `build/clion-debug` and `build/clion-release` instead.

`srbBenchmark` measures 100 SRB puts per sample without a concurrent consumer. `ClientBenchmark` uses a loopback sender, 10 million prepared messages and a 4 GiB ring; it needs substantial RAM and excludes TLS, queue filters and archiving. Run dedicated benchmarks in Release without a debugger and interpret their scope accordingly.
