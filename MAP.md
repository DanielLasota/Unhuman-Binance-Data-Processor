# Project map

Rules: [AGENTS.md](AGENTS.md). Evidence: [PROJECT_STATE.md](PROJECT_STATE.md). Runtime contracts: [IMPLEMENTATION.md](IMPLEMENTATION.md).

Primary design: [architecture v0.2](binance_architecture_v0_2/DECISIONS.md). The user's explicit requirement to preserve Python TQ/DDQ equality predicates overrides its proposed replacement predicates.

## Structure

| Path | Responsibility / Python counterpart |
| --- | --- |
| `bin/Main.cpp`, `bin/Config.example.json` | Fixed configuration path, no-argument startup and continuous wait / `bin/main_data_sink.py` |
| `data_sink/DataSinkFacade.*` | `BinanceDataSink`, `launchDataSink`, thread lifecycle and errors / `data_sink/data_sink_facade.py` |
| `core/StreamSrv.*` | `StreamService`, six ingress owners, old/new sockets, direct TQ/DDQ mode changes and queue-owned completion flags and reconnects with fixed startup instruments / `stream_srv.py` |
| `core/Client.*` | `Client`, raw feeds, timestamped delivery, non-stream replies consumed in poll before SRB and explicit overruns / `client.py` |
| `core/WebSocket.*` | Custom HTTP upgrade and RFC 6455 parser, fragmentation, UTF-8, ping/pong, masking, close |
| `core/Network.*` | curl TCP/TLS connect-only adapter, HTTP, crypto and SigV4 transport |
| `core/SharedRingBuffer.*` | One SPSC byte ring, msg/ts/cid API, 13-byte framing, masked indices, release/acquire publication, owned receive string, `apSrbIdx(market, streamType)` lane mapping |
| `core/SrbPool.hpp` | Six explicitly initialized SharedRingBuffer members, indexed borrowed pointers and getSrb(market, streamType); owned by BinanceDataSink and shared with the workers |
| `core/QueuePool.hpp` | QueuePoolDataSink: six explicit named TQ/DDQ fields, queueLookup and getQueue / user-provided Python layout, saving scope only |
| `core/TradeQueue.*`, `core/DifferenceDepthQueue.*` | Python strategies and equality predicates, mutex-protected mode changes/put, atomic didWsSwitch and accepted borrowed views / `trade_queue.py`, `difference_depth_queue.py` |
| `core/QueuedMessage.hpp` | Borrowed raw JSON plus compatible receive timestamp |
| `core/DataCollector.*` | One-record round-robin polling, existing TQ/DDQ APIs, owning archive deque and separate writer / `data_collector.py` |
| `core/ArchiveSegmentStore.*` | Per-instrument buffers and timed flush; Python archive names, sequential RAM ZIP/upload, incremental local output / `archive_worker.py` |
| `core/DataWriter.*` | Python `DataWriter` methods; exclusive files, retries, fallback and incremental `ArchiveOutput` |
| `core/ZipWriter.*` | ZIP64, DEFLATE level 9, CRC and central directory |
| `core/SpoolBudget.hpp` | Shared disk reservations for emergency ZIPs and release after recovery upload |
| `cloud_storage_clients/S3Client.*` | Backblaze endpoint, signed PUT, bounded multipart and abort |
| `core/SnapshotSrv.*` | Periodic snapshots, midnight alignment and `_rq`/`_rc` / `snapshot_srv.py` |
| `core/EmergencySender.*` | Shared spool-budget initialization, ZIP spool upload/retry, deletion after success and restart recovery / `emergency_sender.py` |
| `core/URLFactory.*`, `core/Logo.hpp` | Original URLs and banner |
| `enums/` | Original enums/configuration names plus `RuntimeCfg` and JSON loader |
| `utils/FileUtils.*`, `utils/Runtime.*` | Archive basenames, timestamps, affinity, JSON helpers and failure propagation |
| `test/URLFactoryTest.cpp` | Existing nine URL assertions |
| `core/Exceptions.hpp` | Source-compatible `ClassInstancesAmountLimitException` for both queue registries |
| `test/TradeQueueTest.cpp` | All 18 Python `TestTradeQueue` cases in source order, including exact input strings |
| `test/DifferenceDepthQueueTest.cpp` | All 27 Python `TestDifferenceDepthQueue` cases in source order, including the 129-message fixture and 1,000-run benchmark |
| `test/QueueTestSupport.hpp` | Independent JSON formatting/expected-output helpers and named test runner; no added framework |
| `test/RuntimeTest.cpp` | Configuration, writer/spool and transport harness; timed sink runner for IntegrationTest |
| `test/SrbTest.cpp`, `test/CollectorTest.cpp` | Byte-ring ownership/concurrency/allocation checks, latency measurement and collector/filter/writer tests, linked into RuntimeTest |
| `test/ClientBenchmark.cpp` | C++ loopback WebSocket benchmark in `RuntimeTest --benchmark-client`: 10 million prepared trade messages into an undrained SRB; verification after timing |
| `test/IntegrationTest.py` | Local WSS/HTTP fixture, ZIP readers, signature verifier and persistence checks |
| `test/ArchiveUploadTest.py` | Local S3 regression using RuntimeTest: Python names, collisions, rotation, local output, RAM ZIPs, retries, recovery, snapshots, multipart and spool exhaustion |
| `cmake/Dependencies.cmake` | Version/hash-pinned curl, zlib and simdjson; downloads remain in build output |

## Ownership and API

Lane indices 0–2 are Spot/USD-M/COIN-M trades; 3–5 are their depth feeds. `SrbPool` owns six named SharedRingBuffer members and exposes their pointers in this index order. getSrb resolves the existing market/stream mapping. Default ingress logical CPU IDs in `RuntimeCfg::clientsCpus` are 2, 4, 6, 8, 10 and 12 in lane order; application-owned downstream threads and the `run` caller use CPU 0. All six rings are allocated at construction, including unconfigured markets (96 MiB total with the default capacity). Only configured lanes start clients and are polled by the collector. With thread pinning enabled, every configured lane's CPU ID must be available or startup fails. JSON `runtime.ingressCpus` overrides this mapping; `runtime.pinThreads=false` disables pinning.

Every ingress byte ring has one producer and one collector consumer. Old/new sockets share that producer and ring. The SRB exposes putNowait(msg, ts, cid) and getNowait(msg, ts, cid), with output references for the latter. It carries only WebSocket messages, without control records or connection counters. The collector copies out one record, runs TQ/DDQ and immediately materializes accepted results through getNowait before reusing its receive string. An owning std::deque, mutex and condition variable connect it to the archive worker; I/O runs outside the mutex. There are no batches or recycle/completion queues. The collector busy-polls; the archive deque is intentionally unbounded in v1. See IMPLEMENTATION.md for memory and shutdown contracts.

`BinanceDataSink(cfg).run()` starts threads and returns. `requestStop()` signals; `stop()` joins workers and propagates the first failure. EmergencySender borrows the same atomic stopFlag as the other services. A stop request cancels emergency recovery immediately; the sink joins its thread after ingress, snapshot and collector workers. `launchDataSink` returns an owning `unique_ptr`.

For Backblaze, the sink constructs EmergencySender before the collector and snapshot service. EmergencySender accepts a mutable configuration, creates its shared spool budget when absent and stores the same pointer in its own configuration copy. Later writers copy that initialized configuration, so fallback reservations and recovery releases use one counter. An existing budget is retained.

The sink constructor prints the optional logo and `DataSinkCfg::prettyPrint()` before worker startup. The printed effective configuration includes instruments, timing, save settings and runtime limits; blob parameters are omitted and endpoint overrides are masked. `Client::run/close` print market/stream Starting/Closing; `StreamService` prints rotation start and success after TQ/DDQ reports didWsSwitch and the old client closes. Production console messages use direct `std::cout` with a newline, without a logger, prefixes, levels or application-level output locking. StreamService writes no continuity JSONL files.

BinanceDataSink owns QueuePoolDataSink and passes it by reference to StreamService and DataCollector. QueuePoolDataSink owns six explicit named TQ/DDQ fields, including unconfigured markets. queueLookup maps (market, streamType) to variants of borrowed pointers to those fields; getQueue returns the existing lookup entry or nullptr for a missing key. There is no pool inheritance or construction loop, and no stored cfg copy. The noncopyable/nonmovable queue members keep these pointers stable for the pool lifetime. Configured pair counts are supplied to the existing constructors. SrbPool initializes all six SRBs before workers start; unused markets are skipped according to the startup configuration. Each streamLoop receives its concrete queue, calls setSwitchingWsMode directly and consumes its atomic didWsSwitch. A queue mutex serializes put and public strategy setters. The sink retains queues until workers join. Lane, QueueFlags and the collector control protocol are absent. StreamSrv.hpp does not depend on DataCollector.hpp.

Stream and snapshot instruments remain fixed for the lifetime of the sink. The service/client subscription update APIs and command queues are removed; the original queue compatibility methods and command enum remain without a runtime subscription-change caller. Reconnect immediately replaces the client with the same CID and preserves the filter state. Client::poll ignores successful replies and throws on server shutdown, rejection or malformed non-stream JSON; StreamService handles these exceptions like connection failures. Rotation calls setSwitchingWsMode before polling the candidate and consumes didWsSwitch after Python equality. The setter takes the queue mutex and returns after changing the strategy. There is no wait for an empty ring or collector acknowledgement; older pending records are processed by the current strategy. See IMPLEMENTATION.md for the boolean-CID boundary limitation.

StreamService serializes rotations with overlapLock. Each lane keeps one deadline: the next rotation while newCli is absent, or the overlap timeout while newCli exists. A local closeClient helper suppresses close errors only during reconnect cleanup and normal shutdown; closing the old client at cutover retains failure propagation.

This repository supports saving only: JSON, ZIP and Backblaze. ListenerQueuePool, shared listener output, DataListenerFacade, Observer and stream/snapshot callbacks are absent. The former listen_only_for_test_purposes configuration value is rejected. SnapshotSrv always uses DataWriter. Listener work belongs in a separate repository.

`DataWriter` exposes `saveData`, `writeToJson`, `writeToZip`, `sendZippedJson`, `stop` and bounded-file upload. `ArchiveOutput` adds incremental output. `InstrumentMatrix` provides `getPairs`, `getMarkets`, `addPair`, `removePair`. `BlobConnParams::loadEnvironment` reads the original four variable names without logging their values.

For Backblaze, the archive worker retains per-instrument JSON in RAM until the existing time/byte/record boundary, then compresses and uploads one ZIP at a time. SnapshotSrv also uses direct RAM ZIP uploads. DataWriter compresses once and reuses the bytes through five upload attempts; only exhaustion writes the ZIP under `savePath/spool`. Successful primary uploads create no local files. S3Client shares single/multipart upload logic for memory and files. EmergencySender waits `retryIntervalSeconds` before each recovery pass, including startup, and removes each ZIP after a successful upload. It also recovers older ZIP names without requiring a sidecar. The byte-ring redesign preserves the worker topology while replacing slab ownership with owning strings in the collector archive deque. No crash-time RAM dump is provided; primary retries occupy the archive/snapshot worker and can delay shutdown. See IMPLEMENTATION.md for memory and backpressure limits.

Archive names end at the Python UTC timestamp; session IDs, window/part counters, manifests and upload metadata logs are removed. Segment state retains only output/data, record/byte counts and filename. The last filename remains after closing so another archive for the same key in that second fails explicitly. Rotation schedules the next flush from completion time, as in Python.

`DataSinkCfg::fromFile` optionally reads the JSON `envFile` into blob parameters, resolving relative paths against the configuration directory. File values override process variables without modifying them; explicit JSON endpoint/bucket values override the file. Missing or malformed selected files fail loading without exposing their contents. Backblaze validation adds HTTPS to bare B2 S3 hostnames. `RuntimeTest` covers file parsing, precedence, validation and secret omission; its `--check-config` mode checks a supplied configuration without network requests.

Queue registries are mutex-protected. `clearInstances()` forgets registrations even while objects remain alive, matching Python; destruction removes only that object's registration. `globalQueue` optionally supplies a borrowed `std::queue<std::string>*`, exposed as `srb`. This legacy standalone queue argument is unused by QueuePool; filter operations affect only the local queue. The production ingress byte ring remains separate; the collector drains each accepted borrowed view before reusing its receive string. DDQ grants its test class friendship to inspect the original comparison windows without exposing the strategy publicly.

## Build

Shared CLion profiles in `.idea/cmake.xml` explicitly enable `BUILD_TESTING=ON` in both Debug and Release. Build the test targets before invoking CTest; CTest itself does not compile executables. The native build directories are `build/clion-debug` and `build/clion-release`, independent of `build/cli`.

The shared `.run/ClientBenchmark.run.xml` configuration runs the existing `RuntimeTest` target with `--benchmark-client`, selects Release and builds the target before launch. Select `ClientBenchmark` in the CLion run menu and use Run for timing.

The root `.clang-format` applies to C++ sources and `.hpp` headers, with four-space indentation and `ColumnLimit: 120`. Short signatures and template argument lists stay compact using `BinPackParameters: OnePerLine`; multiline signatures place one parameter per line between separate parenthesis lines. `MaxEmptyLinesToKeep: 2` preserves two empty lines after includes when present; it cannot insert them automatically and also permits two empty lines elsewhere. Constructor initializer lists use a colon directly after the signature, then one initializer per line with four-space indentation; long initializers still wrap at 120 columns. Function braces remain attached. Access labels (`public:`, `private:`, `protected:`) are indented one level inside the class, with members one further level deeper (`IndentAccessModifiers: true`). `.editorconfig` sets the editor line length to 120. Local CLion project code style also sets right and soft margins to 120; these IDE settings are ignored by Git. Local CLion formatter executable settings must point to `clang-format.exe`, not the style file.

One Intel C/C++ toolchain and one application target, with Debug and Release profiles. `BUILD_TESTING=ON` adds `URLFactoryTest`, `RuntimeTest`, `TradeQueueTest`, `DifferenceDepthQueueTest` and two Python CTest entries (ArchiveUploadTest and IntegrationTest). IntegrationTest invokes the timed sink runner in RuntimeTest, not the no-argument application. The 45 queue cases are individually registered as `TestTradeQueue::test_*` and `TestDifferenceDepthQueue::test_*`; CTest dependencies preserve source order even with parallel scheduling. Each queue executable also runs its full ordered suite without arguments, or one original method name supplied as its argument. Assertions stay active in Release. The CLion application runs from `bin/` without arguments; `Main.cpp` selects the configuration path. CLI output remains `build/cli`. Linux branches were not built in this Windows session.

The C++ configuration member is `DataSinkCfg::runtimeCfg`; JSON retains the `runtime` object and the `ingressCpus` key mapped to `RuntimeCfg::clientsCpus`. The transport configuration uses JSON `runtime.srbCapacityBytes` (default 16 MiB per lane) and `maxMessageBytes`. Removed slab/batch/drain settings fail loading. The sink exposes no status report or receive/byte/accepted/overrun counters. Buffer exhaustion still fails explicitly.

`RuntimeTest --benchmark-client` is registered in CTest as `ClientBenchmark`, so CLion's `All CTest` includes it. It has a 600-second timeout and runs without other concurrent CTest entries. It prepares 10 million unique 224-byte JSON trade payloads and their WebSocket frames, performs a 100,000-message warmup, then measures three runs with a 4 GiB SRB and no concurrent consumer. The test-only `ClientBenchmark` friend reads SRB publication position once per poll to detect the final successful put without instrumenting production message handling. Full payload/order/timestamp/CID/count verification happens after timing. See IMPLEMENTATION.md for scope, memory requirements and invocation.
