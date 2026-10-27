# Project map

Rules: [AGENTS.md](AGENTS.md). Evidence: [PROJECT_STATE.md](PROJECT_STATE.md). Runtime contracts: [IMPLEMENTATION.md](IMPLEMENTATION.md).

Primary design: [architecture v0.2](binance_architecture_v0_2/DECISIONS.md). The user's explicit requirement to preserve Python TQ/DDQ equality predicates overrides its proposed replacement predicates.

## Structure

| Path | Responsibility / Python counterpart |
| --- | --- |
| `bin/Main.cpp`, `bin/Config.example.json` | Fixed configuration path, no-argument startup and continuous wait / `bin/main_data_sink.py` |
| `data_sink/DataSinkFacade.*` | `BinanceDataSink`, `launchDataSink`, thread lifecycle and errors / `data_sink/data_sink_facade.py` |
| `data_listener/DataListenerFacade.*` | `BinanceDataListener`, observers and launch helper / `listener/listener_facade.py` |
| `core/StreamSrv.*` | `StreamService`, six ingress owners, old/new sockets, generation acknowledgements, subscription commands / `stream_srv.py` |
| `core/Client.*` | `Client`, raw feeds, timestamped delivery and explicit overruns / `client.py` |
| `core/WebSocket.*` | Custom HTTP upgrade and RFC 6455 parser, fragmentation, UTF-8, ping/pong, masking, close |
| `core/Network.*` | curl TCP/TLS connect-only adapter, HTTP, crypto and SigV4 transport |
| `core/SpscRingBuffer.hpp` | Bounded descriptor ring, separate cache lines, cached remote cursors, release/acquire publication |
| `core/SharedRingBuffer.*` | Preallocated normal/large slabs, `MsgRef`, `BatchRef`, ready/recycle rings, partial batches |
| `core/QueueFlagsPool.hpp` | Per-lane atomic generation requests/acknowledgements; `apChannelIdx(market, streamType)` maps market/stream pairs to channel indices 0–5 / `queue_flags_pool.py` |
| `core/TradeQueue.*`, `core/DifferenceDepthQueue.*` | Python strategies and equality predicates; accepted borrowed views / `trade_queue.py`, `difference_depth_queue.py` |
| `core/QueuedMessage.hpp` | Borrowed raw JSON plus compatible receive timestamp |
| `core/DataCollector.*` | Bounded round-robin metadata parsing, filtering, archive dispatch and reclamation / `data_collector.py` |
| `core/ArchiveSegmentStore.*` | Per-instrument buffers and timed flush; Python archive names, sequential RAM ZIP/upload, incremental local output / `archive_worker.py` |
| `core/DataWriter.*` | Python `DataWriter` methods; exclusive files, retries, fallback and incremental `ArchiveOutput` |
| `core/ZipWriter.*` | ZIP64, DEFLATE level 9, CRC and central directory |
| `core/SpoolBudget.hpp` | Shared disk reservations for emergency ZIPs and release after recovery upload |
| `cloud_storage_clients/S3Client.*` | Backblaze endpoint, signed PUT, bounded multipart and abort |
| `core/SnapshotSrv.*` | Periodic snapshots, midnight alignment and `_rq`/`_rc` / `snapshot_srv.py` |
| `core/EmergencySender.*` | ZIP spool upload/retry, deletion after success and restart recovery / `emergency_sender.py` |
| `core/URLFactory.*`, `core/Logo.hpp` | Original URLs and banner |
| `enums/` | Original enums/configuration names plus `RuntimeCfg` and JSON loader |
| `utils/FileUtils.*`, `utils/Runtime.*` | Archive basenames, timestamps, affinity, JSON helpers and failure propagation |
| `utils/Logger.hpp` | Serialized console records with UTC millisecond timestamps, service name, process ID and INFO/WARNING/ERROR levels |
| `test/URLFactoryTest.cpp` | Existing nine URL assertions |
| `core/Exceptions.hpp` | Source-compatible `ClassInstancesAmountLimitException` for both queue registries |
| `test/TradeQueueTest.cpp` | All 18 Python `TestTradeQueue` cases in source order, including exact input strings |
| `test/DifferenceDepthQueueTest.cpp` | All 27 Python `TestDifferenceDepthQueue` cases in source order, including the 129-message fixture and 1,000-run benchmark |
| `test/QueueTestSupport.hpp` | Independent JSON formatting/expected-output helpers and named test runner; no added framework |
| `test/RuntimeTest.cpp` | SPSC concurrency/lifetime, writer, spool limit and transport harness; no TQ/DDQ tests |
| `test/IntegrationTest.py` | Local WSS/HTTP fixture, ZIP readers, signature verifier and persistence checks |
| `test/ArchiveUploadTest.py` | Local S3 regression using RuntimeTest: Python names, collisions, rotation, local output, RAM ZIPs, retries, recovery, snapshots, multipart and spool exhaustion |
| `cmake/Dependencies.cmake` | Version/hash-pinned curl, zlib and simdjson; downloads remain in build output |

## Ownership and API

Lane indices 0–2 are Spot/USD-M/COIN-M trades; 3–5 are their depth feeds. Default ingress logical CPU IDs are 1–6; application-owned downstream threads and the `run` caller use CPU 0. Unconfigured markets allocate no channels.

Every ingress ring has one producer and one collector consumer. Both sockets during overlap belong to that producer. Slabs pass through ingress → collector → archive → collector → ingress. Only the collector produces reclamations; archive completion uses its own SPSC. Payloads remain immutable until reclamation.

`BinanceDataSink(cfg).run()` starts threads and returns. `requestStop()` signals; `stop()` joins workers and propagates the first failure. `status()` reports aggregate and lane counters. `launchDataSink` returns an owning `unique_ptr`.

The sink constructor logs the optional logo and `DataSinkCfg::prettyPrint()` before worker startup. The printed effective configuration includes instruments, timing, save settings and runtime limits; blob parameters are omitted and endpoint overrides are masked. `Client::run/close` log market/stream Starting/Closing; `StreamService` logs rotation start and success only after the matching collector acknowledgement and old-client close. All production console messages use `logMessage`; INFO goes to stdout, WARNING/ERROR to stderr. The service label identifies the caller's role in this single-process implementation; the ID is the actual process ID. Multiline records share one prefix and one mutex-protected write. Continuity JSONL records retain their existing schema.

`StreamService::updateSubscriptions(action, market, pair)` queues changes for both feeds of an already configured market. Ordered subscription/reconnect records apply changes outside overlap and explicitly record a reconnect gap. Snapshot subscriptions retain the startup configuration.

`BinanceDataListener` exposes `attach`, `detach`, `notify`, `run`, `shutdown` and shared observers. Callbacks are serialized and views are callback-scoped. Shutdown inside a callback only signals; external shutdown/destruction completes joins.

`DataWriter` exposes `saveData`, `writeToJson`, `writeToZip`, `sendZippedJson`, `stop` and bounded-file upload. `ArchiveOutput` adds incremental output. `InstrumentMatrix` provides `getPairs`, `getMarkets`, `addPair`, `removePair`. `BlobConnParams::loadEnvironment` reads the original four variable names without logging their values.

For Backblaze, the archive worker retains per-instrument JSON in RAM until the existing time/byte/record boundary, then compresses and uploads one ZIP at a time. SnapshotSrv also uses direct RAM ZIP uploads. DataWriter compresses once and reuses the bytes through five upload attempts; only exhaustion writes the ZIP under `savePath/spool`. Successful primary uploads create no local files. S3Client shares single/multipart upload logic for memory and files. EmergencySender waits `retryIntervalSeconds` before each recovery pass, including startup, and removes each ZIP after a successful upload. It also recovers older ZIP names without requiring a sidecar. No client, collector, queue ownership or thread topology changes are involved. No crash-time RAM dump is provided; primary retries occupy the archive/snapshot worker and can delay shutdown. See IMPLEMENTATION.md for memory and backpressure limits.

Archive names end at the Python UTC timestamp; session IDs, window/part counters, manifests and upload metadata logs are removed. Segment state retains only output/data, record/byte counts and filename. The last filename remains after closing so another archive for the same key in that second fails explicitly. Rotation schedules the next flush from completion time, as in Python.

`DataSinkCfg::fromFile` optionally reads the JSON `envFile` into blob parameters, resolving relative paths against the configuration directory. File values override process variables without modifying them; explicit JSON endpoint/bucket values override the file. Missing or malformed selected files fail loading without exposing their contents. Backblaze validation adds HTTPS to bare B2 S3 hostnames. `RuntimeTest` covers file parsing, precedence, validation and secret omission; its `--check-config` mode checks a supplied configuration without network requests.

Queue registries are mutex-protected. `clearInstances()` forgets registrations even while objects remain alive, matching Python; destruction removes only that object's registration. `globalQueue` optionally supplies a borrowed `std::queue<std::string>*`, exposed as `srb`. Filter operations affect only the local queue. The production ingress/SPSC ownership path remains separate. DDQ grants its test class friendship to inspect the original comparison windows without exposing the strategy publicly.

## Build

Shared CLion profiles in `.idea/cmake.xml` explicitly enable `BUILD_TESTING=ON` in both Debug and Release. Build the test targets before invoking CTest; CTest itself does not compile executables. The native build directories are `build/clion-debug` and `build/clion-release`, independent of `build/cli`.

The root `.clang-format` applies to C++ sources and `.hpp` headers. Indentation and continuation indentation use four spaces, matching the Python reference. Multiline signatures place parameters between separate opening and closing parenthesis lines. `ColumnLimit: 10000` avoids the bundled formatter's preservation of the first declaration parameter on the opening line with a zero limit, while leaving ordinary long lines unrestricted. Local CLion formatter executable settings must point to `clang-format.exe`, not the style file.

One Intel C/C++ toolchain and one application target, with Debug and Release profiles. `BUILD_TESTING=ON` adds `URLFactoryTest`, `RuntimeTest`, `TradeQueueTest`, `DifferenceDepthQueueTest` and a Python integration CTest entry. The 45 queue cases are individually registered as `TestTradeQueue::test_*` and `TestDifferenceDepthQueue::test_*`; CTest dependencies preserve source order even with parallel scheduling. Each queue executable also runs its full ordered suite without arguments, or one original method name supplied as its argument. Assertions stay active in Release. The CLion application runs from `bin/` without arguments; `Main.cpp` selects the configuration path. CLI output remains `build/cli`. Linux branches were not built in this Windows session.
