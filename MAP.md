# Project map

Rules: [AGENTS.md](AGENTS.md). Evidence: [PROJECT_STATE.md](PROJECT_STATE.md). Runtime contracts: [IMPLEMENTATION.md](IMPLEMENTATION.md).

Primary design: [architecture v0.2](binance_architecture_v0_2/DECISIONS.md). The user's explicit requirement to preserve Python TQ/DDQ equality predicates overrides its proposed replacement predicates.

## Structure

| Path | Responsibility / Python counterpart |
| --- | --- |
| `bin/Main.cpp`, `bin/Config.example.json` | Fixed configuration path, no-argument startup and continuous wait / `bin/main_data_sink.py` |
| `data_sink/DataSinkFacade.*` | `BinanceDataSink`, `launchDataSink`, thread lifecycle and errors / `data_sink/data_sink_facade.py` |
| `data_listener/DataListenerFacade.*` | `BinanceDataListener`, observers and launch helper / `listener/listener_facade.py` |
| `core/StreamSrv.*` | `StreamService`, six ingress owners, old/new sockets, boolean rotation acknowledgements and reconnects with fixed startup instruments / `stream_srv.py` |
| `core/Client.*` | `Client`, raw feeds, timestamped delivery and explicit overruns / `client.py` |
| `core/WebSocket.*` | Custom HTTP upgrade and RFC 6455 parser, fragmentation, UTF-8, ping/pong, masking, close |
| `core/Network.*` | curl TCP/TLS connect-only adapter, HTTP, crypto and SigV4 transport |
| `core/SharedRingBuffer.*` | One SPSC byte ring, msg/ts/cid API, 13-byte framing, masked indices, release/acquire publication and owned receive string |
| `core/QueueFlags.hpp` | Plain per-lane atomic boolean requests/acknowledgements without CID storage or a pool wrapper; `apSrbIdx(market, streamType)` maps market/stream pairs to SRB indices 0–5 / `queue_flags_pool.py` |
| `core/TradeQueue.*`, `core/DifferenceDepthQueue.*` | Python strategies and equality predicates; accepted borrowed views / `trade_queue.py`, `difference_depth_queue.py` |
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

Lane indices 0–2 are Spot/USD-M/COIN-M trades; 3–5 are their depth feeds. `Srbs` is the six-entry array of owned SharedRingBuffer instances. Default ingress logical CPU IDs in `RuntimeCfg::clientsCpus` are 2, 4, 6, 8, 10 and 12 in lane order; application-owned downstream threads and the `run` caller use CPU 0. Unconfigured markets allocate no rings. With thread pinning enabled, every configured lane's CPU ID must be available or startup fails. JSON `runtime.ingressCpus` overrides this mapping; `runtime.pinThreads=false` disables pinning.

Every ingress byte ring has one producer and one collector consumer. Old/new sockets share that producer and ring. The SRB exposes putNowait(msg, ts, cid) and getNowait(msg, ts, cid), with output references for the latter. It carries only WebSocket messages, without control records or connection counters. The collector copies out one record, runs TQ/DDQ and immediately materializes accepted results through getNowait before reusing its receive string. An owning std::deque, mutex and condition variable connect it to the archive worker; I/O and observers run outside the mutex. There are no batches or recycle/completion queues. The collector busy-polls; the archive deque is intentionally unbounded in v1. See IMPLEMENTATION.md for memory and shutdown contracts.

`BinanceDataSink(cfg).run()` starts threads and returns. `requestStop()` signals; `stop()` joins workers and propagates the first failure. `status()` reports aggregate and lane counters. `launchDataSink` returns an owning `unique_ptr`.

For Backblaze, the sink constructs EmergencySender before the collector and snapshot service. EmergencySender accepts a mutable configuration, creates its shared spool budget when absent and stores the same pointer in its own configuration copy. Later writers copy that initialized configuration, so fallback reservations and recovery releases use one counter. An existing budget is retained.

The sink constructor prints the optional logo and `DataSinkCfg::prettyPrint()` before worker startup. The printed effective configuration includes instruments, timing, save settings and runtime limits; blob parameters are omitted and endpoint overrides are masked. `Client::run/close` print market/stream Starting/Closing; `StreamService` prints rotation start and success only after the matching collector acknowledgement and old-client close. Production console messages use direct `std::cout` with a newline, without a logger, prefixes, levels or application-level output locking. StreamService writes no continuity JSONL files.

BinanceDataSink owns a fixed `std::array<QueueFlags, 6>` shared by reference with StreamService and DataCollector. Each streamLoop receives its lane's `QueueFlags&`; the collector accesses the same array by SRB index. The sink retains the array until all workers are joined. QueueFlagsPool and its configuration constructor/getFlags lookup are removed. Only the collector changes TQ/DDQ strategies and publishes switch completion; ingress requests changes through the atomic flags.

Stream and snapshot instruments remain fixed for the lifetime of the sink. The service/client subscription update APIs and command queues are removed; the original queue compatibility methods and command enum remain without a runtime subscription-change caller. With socket polling paused during reconnect, StreamService publishes the reset request through its lane's QueueFlags reference and waits for the collector to drain the ring and acknowledge the reset before receiving from the next connection. Reconnect preserves the client's CID and the collector's acceptedCid/notAcceptedCid, startup pair list and count; QueueFlags stores no CID. Rotation similarly waits for the drained-ring switching-mode acknowledgement before polling the candidate; didWsSwitch confirms Python state equality using a bool.

StreamService serializes rotations with overlapLock. Each lane keeps one deadline: the next rotation while newCli is absent, or the overlap timeout while newCli exists. A local closeClient helper suppresses close errors only during reconnect cleanup and normal shutdown; closing the old client at cutover retains failure propagation.

`BinanceDataListener` exposes `attach`, `detach`, `notify`, `run`, `shutdown` and shared observers. Callbacks are serialized and views are callback-scoped. Shutdown inside a callback only signals; external shutdown/destruction completes joins.

`DataWriter` exposes `saveData`, `writeToJson`, `writeToZip`, `sendZippedJson`, `stop` and bounded-file upload. `ArchiveOutput` adds incremental output. `InstrumentMatrix` provides `getPairs`, `getMarkets`, `addPair`, `removePair`. `BlobConnParams::loadEnvironment` reads the original four variable names without logging their values.

For Backblaze, the archive worker retains per-instrument JSON in RAM until the existing time/byte/record boundary, then compresses and uploads one ZIP at a time. SnapshotSrv also uses direct RAM ZIP uploads. DataWriter compresses once and reuses the bytes through five upload attempts; only exhaustion writes the ZIP under `savePath/spool`. Successful primary uploads create no local files. S3Client shares single/multipart upload logic for memory and files. EmergencySender waits `retryIntervalSeconds` before each recovery pass, including startup, and removes each ZIP after a successful upload. It also recovers older ZIP names without requiring a sidecar. The byte-ring redesign preserves the worker topology while replacing slab ownership with owning strings in the collector archive deque. No crash-time RAM dump is provided; primary retries occupy the archive/snapshot worker and can delay shutdown. See IMPLEMENTATION.md for memory and backpressure limits.

Archive names end at the Python UTC timestamp; session IDs, window/part counters, manifests and upload metadata logs are removed. Segment state retains only output/data, record/byte counts and filename. The last filename remains after closing so another archive for the same key in that second fails explicitly. Rotation schedules the next flush from completion time, as in Python.

`DataSinkCfg::fromFile` optionally reads the JSON `envFile` into blob parameters, resolving relative paths against the configuration directory. File values override process variables without modifying them; explicit JSON endpoint/bucket values override the file. Missing or malformed selected files fail loading without exposing their contents. Backblaze validation adds HTTPS to bare B2 S3 hostnames. `RuntimeTest` covers file parsing, precedence, validation and secret omission; its `--check-config` mode checks a supplied configuration without network requests.

Queue registries are mutex-protected. `clearInstances()` forgets registrations even while objects remain alive, matching Python; destruction removes only that object's registration. `globalQueue` optionally supplies a borrowed `std::queue<std::string>*`, exposed as `srb`. Filter operations affect only the local queue. The production ingress byte ring remains separate; the collector drains each accepted borrowed view before reusing its receive string. DDQ grants its test class friendship to inspect the original comparison windows without exposing the strategy publicly.

## Build

Shared CLion profiles in `.idea/cmake.xml` explicitly enable `BUILD_TESTING=ON` in both Debug and Release. Build the test targets before invoking CTest; CTest itself does not compile executables. The native build directories are `build/clion-debug` and `build/clion-release`, independent of `build/cli`.

The shared `.run/ClientBenchmark.run.xml` configuration runs the existing `RuntimeTest` target with `--benchmark-client`, selects Release and builds the target before launch. Select `ClientBenchmark` in the CLion run menu and use Run for timing.

The root `.clang-format` applies to C++ sources and `.hpp` headers. Indentation and continuation indentation use four spaces, matching the Python reference. Single-parameter function and constructor signatures stay on one line; signatures with multiple parameters place parameters between separate opening and closing parenthesis lines. At most one consecutive empty line is preserved. `ColumnLimit: 10000` avoids the bundled formatter's preservation of the first declaration parameter on the opening line with a zero limit, while leaving ordinary long lines unrestricted. Local CLion formatter executable settings must point to `clang-format.exe`, not the style file.

One Intel C/C++ toolchain and one application target, with Debug and Release profiles. `BUILD_TESTING=ON` adds `URLFactoryTest`, `RuntimeTest`, `TradeQueueTest`, `DifferenceDepthQueueTest` and two Python CTest entries (ArchiveUploadTest and IntegrationTest). IntegrationTest invokes the timed sink runner in RuntimeTest, not the no-argument application. The 45 queue cases are individually registered as `TestTradeQueue::test_*` and `TestDifferenceDepthQueue::test_*`; CTest dependencies preserve source order even with parallel scheduling. Each queue executable also runs its full ordered suite without arguments, or one original method name supplied as its argument. Assertions stay active in Release. The CLion application runs from `bin/` without arguments; `Main.cpp` selects the configuration path. CLI output remains `build/cli`. Linux branches were not built in this Windows session.

The C++ configuration member is `DataSinkCfg::runtimeCfg`; JSON retains the `runtime` object and the `ingressCpus` key mapped to `RuntimeCfg::clientsCpus`. The transport configuration uses JSON `runtime.srbCapacityBytes` (default 16 MiB per lane) and `maxMessageBytes`. Removed slab/batch/drain settings fail loading. Receive/byte counters now report consumed stream messages from the collector; accepted counts archive-deque admission, and no slab high-water field is reported.

`RuntimeTest --benchmark-client` is registered in CTest as `ClientBenchmark`, so CLion's `All CTest` includes it. It has a 600-second timeout and runs without other concurrent CTest entries. It prepares 10 million unique 224-byte JSON trade payloads and their WebSocket frames, performs a 100,000-message warmup, then measures three runs with a 4 GiB SRB and no concurrent consumer. The test-only `ClientBenchmark` friend reads SRB publication position once per poll to detect the final successful put without instrumenting production message handling. Full payload/order/timestamp/CID/count verification happens after timing. See IMPLEMENTATION.md for scope, memory requirements and invocation.
