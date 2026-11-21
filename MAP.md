# Project map

WebSocket lifecycle console messages (Starting, Closing, started changing ws and websockets switched successfully) use getUtcIsoTs from utils/TimeUtils.hpp as a UTC ISO 8601 millisecond prefix. Client and StreamService emit them directly through std::cout.

## Configuration parsing simplification - 2026-11-19

`DataSinkCfg::fromFile` checks lookup errors directly for optional scalar fields and required/removed keys, selects save targets with direct branches, and reads the required ingress CPU array without an optional-field wrapper. Missing `streamTypes` in a market object retains Depth and Trade, matching legacy arrays; an explicit empty list still disables that market. `validate` obtains the active markets once and validates/normalizes each instrument in one character loop. Required settings, numeric bounds, duplicate rejection, credential precedence and filesystem error propagation remain enforced. No new types, helpers or dependencies were added.

## Configuration display - 2026-11-19

`DataSinkCfg::sourcePath` records the absolute JSON path at load time. `fromFile` uses it for parsing and resolving relative credential-file paths; `prettyPrint` displays it first with JSON string escaping, or `null` for an empty path in programmatic configurations. It is metadata, not a JSON setting.

`DataSinkCfg::prettyPrint` formats the existing nested market objects directly, borrows their streamTypes vectors and uses standard array formatting for ingressCpus. It retains the same output layout, field names, JSON string escaping and omission of blob credentials, with no new formatter types or helper functions.

## Blob connection parameter loading - 2026-11-19

`enums/BlobConnParams.cpp` implements `BlobConnParams::loadEnvFile(path)` and `loadEnvironment()`. The file parser and its private `trim` helper live there. Four direct assignments map recognized names to fields; unquoted comments begin at a leading hash or a hash preceded by a space/tab. `DataSinkCfg::fromFile` reads `blobConnParamsEnv`, resolves its path relative to the JSON directory and calls the method. Parsing, errors and precedence are unchanged: explicit JSON endpoint/bucket values override file values, and process variables fill only disengaged optional fields. No additional types or loader layers are introduced.

## Explicit memory and timeout settings - 2026-11-19

The required sCfg JSON fields are srbCapacityBytes, connTimeOutS, uploadRetryIntervalS, emergencyRetryIntervalS, downstreamCpu and ingressCpus. Timeout names match the C++ fields; former connectTimeoutSeconds/retryDelaySeconds/retryIntervalSeconds keys are no longer read. Missing keys and invalid capacity/timeout values identify the field in the error. The C++ fields are zero-initialized for safety without restoring application defaults. Direct C++ callers must assign them; ClientBenchmark preserves its previous values explicitly. The current platform JSON values, including the user's Linux CPU edits, are preserved and loaded as supplied.

## Explicit CPU configuration - 2026-11-19

bin/winCfg.json provides sCfg.downstreamCpu=10 and sCfg.ingressCpus=[14,0,12,6,2,4]. bin/LinuxCfg.json provides downstreamCpu=0 and ingressCpus=[1,1,1,1,1,1]. The CLI selects the file explicitly; there is no automatic OS selection. Both JSON keys are required. The C++ fields are zero-initialized for memory safety, with no platform mapping; direct C++ callers must assign the intended CPUs. ClientBenchmark explicitly retains its existing CPU mapping. CLion passes winCfg.json. Other settings and credential paths are preserved.

## Configuration key spelling - 2026-11-19

The current case-sensitive JSON keys are sCfg and blobConnParamsEnv. DataSinkCfg::fromFile uses those exact names; prior scfg and envFile keys are no longer read. blobConnParamsEnv selects the existing credentials-file parser, with relative paths resolved against the JSON directory. File values, explicit endpoint/bucket overrides and process-environment fallback retain their existing precedence. Error messages use the new key and do not expose file contents.

## JSON sCfg section - 2026-11-19

DataSinkCfg::fromFile reads runtime settings from the JSON key sCfg, matching bin/winCfg.json. C++ retains cfg.sCfg; prettyPrint labels the section sCfg=sCfg. The old runtime JSON section is no longer read. Memory capacity, timeouts and CPU assignments are required; other omitted sCfg fields retain their existing defaults. This supersedes older JSON key references below.

## Configuration path argument - 2026-11-19

Main.cpp requires exactly one argument and calls DataSinkCfg::fromFile(argv[1]). Missing or extra arguments print usage and return 1 before startup. Relative configuration paths use the working directory; blobConnParamsEnv paths retain their existing resolution against the JSON directory. The shared Release run configuration uses bin/ as its working directory and winCfg.json as its argument. The user's bin/winCfg.json is unchanged, and SIGINT/SIGTERM shutdown is retained. These startup details supersede historical descriptions below.

## Snapshot readiness on Windows - 2026-11-19

The current user-edited Main.cpp loads bin/Config.example.json through its existing absolute Windows path. The active JSON selects BTCUSDT/ETHUSDT Depth and Trade on Spot and USD-M, COIN-M BTCUSD_PERP Trade, Backblaze, 60-second collection and enabled 180-second snapshots. CPU settings use sCfg defaults unless overridden. This supersedes the historical hardcoded startup descriptions below. The shared Release run configuration uses bin/ as its working directory.

URLFactory uppercases a local copy of the REST snapshot symbol, preserving configured lowercase pairs and WebSocket names. SnapshotSrv visits only Depth markets, requests one snapshot per pair, adds epoch-millisecond _rq/_rc and saves through DataWriter. The first cycle waits one interval; subsequent intervals start after saving completes, with the existing midnight adjustment. Download errors skip that pair until a later cycle; filesystem failures propagate to the facade. Backblaze performs five attempts before saving the completed ZIP under savePath/spool for EmergencySender.

The URL regression now covers lowercase/mixed-case Spot and lowercase futures symbols without mutating AssetParams. build/SnapshotCheck.cpp, SnapshotCheck.py and SnapshotCheckBuild.* provide local verification against production objects: real HTTP, independent ZIP/JSON/SigV4 checks, retry/spool/recovery and cancellation. Its test-only network wrapper redirects GETs to a local fixture; live modes use unmodified Binance URLs. No production URL override or service API was added. Evidence is in PROJECT_STATE.md.

## Test directories - 2026-11-19

Regression tests and their support header live in `test/test/`. The two standalone benchmarks live in `test/benchmark/SrbBenchmark.cpp` and `test/benchmark/ClientBenchmark.cpp`. CMake source paths follow this layout; executable names, CTest entries and Release CLion run configurations are unchanged. The legacy runtime/integration section remains skipped.

## Nested C++ market configuration - 2026-11-18

Current Main.cpp also preserves the user's concurrent selection of USD-M BTCUSDT Trade only and Linux cliCpus {1, 2, 1, 2, 1, 2}, with downstream CPU 0. The active receiver uses CPU 2. These settings supersede the historical five-stream/CPU-1 application configuration below.

`InstrumentMatrix::MarketInstruments` groups `pairs` and `streamTypes` inside each of `spot`, `usdMFutures` and `coinMFutures`, matching the JSON layout. The separate streamTypes map is removed. Both stream types remain the default; an explicitly empty streamTypes list disables the market. getPairs/getStreamTypes expose the nested vectors, preserving existing pool and service callers. The JSON loader clears defaults when reading an explicit streamTypes list; legacy pair arrays keep both streams. Main.cpp configures each market in one nested initializer.

## Hardcoded VM startup configuration - 2026-11-17

`bin/Main.cpp` constructs `DataSinkCfg` directly and does not read `Config.example.json` or an env file. Spot and USD-M use BTCUSDT/ETHUSDT Depth and Trade; COIN-M uses BTCUSD_PERP Trade. Backblaze archives are collected every 60 seconds, connections rotate every 1800 seconds, snapshots are disabled, and each configured SRB has 16 MiB. Backblaze connection fields come from the four process environment variables. Run from `bin/` so `../dump/` resolves to the project output directory.

Windows retains downstream CPU 10 and client CPUs 14, 0, 12, 6, 2, 4. Linux uses downstream CPU 0 and receive CPU 1 for every configured stream, targeting the supplied c8ine.xlarge topology where CPUs 0/2 and 1/3 are SMT siblings. Five receive threads share CPU 1; this mapping does not assign each stream a dedicated core. Linux compilation and live behavior still require verification on the VM.

## Configured markets and streams - 2026-11-08

JSON instruments accept a market object with pairs and streamTypes, where the stream names are Depth and Trade. A single market is sufficient. Omitted markets, empty pairs or empty streamTypes allocate no SRBs or queues and start no clients. At least one active market/stream is required. Legacy arrays of pairs retain both stream types. InstrumentMatrix stores pairs and streamTypes together inside each market. Duplicate selections create only one pool entry and controller. SnapshotSrv and t4 are created only with sCfg.snapshots enabled and at least one Depth entry; requests visit only markets configured for Depth. EmergencySender remains Backblaze-only.

Rules: [AGENTS.md](AGENTS.md). Evidence: [PROJECT_STATE.md](PROJECT_STATE.md). Runtime contracts: [IMPLEMENTATION.md](IMPLEMENTATION.md).

Primary design: [architecture v0.2](binance_architecture_v0_2/DECISIONS.md). The user's explicit requirement to preserve Python TQ/DDQ equality predicates overrides its proposed replacement predicates.

## Client threads - 2026-11-07

Client receive threads busy-poll without an idle sleep. WebSocket samples epochNs only after curl_easy_recv returns successful nonempty data, before buffer appending, frame parsing and SRB producer locking. Messages completed by that read share its timestamp; a fragmented message receives the timestamp of the read completing it. CURLE_AGAIN and failed/empty reads do not sample the clock. This records application post-TLS read time rather than kernel/NIC arrival time.

StreamService runs on facade thread t3 and starts up to six streamLoop controller threads, all pinned to cfg.sCfg.downstreamCpu. Each Client owns one std::jthread for connection setup and polling, pinned to cfg.sCfg.cliCpus[apSrbIdx(market, streamType)]. Old/new clients for the same AssetParams share that CPU. Controllers check failure, rotation deadlines and didWsSwitch, sleeping 100 ms between passes without newCli and 1 ms while newCli exists; they do not receive messages. The thread vector is local to StreamService::run().

One local mutex per streamLoop serializes its clients' SRB writes in the receive callback. Socket polling and handshakes stay outside this mutex; Client/SRB putNowait remain unchanged. overlapLock still allows only one candidate across all configured streams, remaining held until the old client joins. The queue enters switching mode before the candidate thread starts. Both clients join before their ring reports producer completion, including failure paths. Client open state is atomic and errors travel through the existing FailureState. Invalid CPU affinity remains fatal rather than triggering connection retries.

## Current pipeline - 2026-11-04

DataSinkFacade assigns t1 to dataCollector, t2 to queueFeeder, t3 to streamSrv, t4 to snapshotSrv and t5 to emergencySender (Backblaze only). Shutdown joins t3, t4 and t2, signals collectorStopFlag, then joins t1 and t5. Startup failure checks t3 before marking SRB producers done when StreamService did not start.

`BinanceDataSink` owns QueueFeeder and DataCollector and runs each through its existing thread error guard. QueueFeeder retains its borrowed queuePool, srbPool and runtimeCfg, affinity and bounded round-robin transfer of at most 64 SRB records per configured queue per pass. It converts ingress nanoseconds to Spot microseconds / Futures milliseconds and delegates filtering to put. QMsg owns the accepted JSON string.

DataCollector borrows cfg, queuePool and its stop flag. Its only operation, run(), waits cfg.time.fileDurationSeconds, takes each queue's current count, consumes that many messages, groups them by market/stream/pair and passes JSON arrays to DataWriter::saveData. Records appended after a queue's count is taken remain for the next cycle. All collection precedes sequential writes; the next interval begins after writing finishes. Empty queues produce no files. Python filenames and receive timestamps are retained; same-second filename reuse fails explicitly. Backblaze uses the existing RAM ZIP upload/retry path and emergency spool on exhausted retries. There is no ArchiveSegmentStore, extra archive worker or size/record rotation in this stage.

Queue get/getNowait, empty, qsize and clear/close share the existing put/strategy mutex. The collector is the sole output consumer. Raw public deque access remains for source-compatible tests and is not safe for concurrent callers. No queue mutex is held while saving/uploading. On shutdown the facade joins ingress and QueueFeeder before setting collectorStopFlag; the collector wakes, drains the final pending messages and exits. Errors propagate through the existing FailureState. Snapshot and emergency services retain their own threads.

The historical collector/archive-worker descriptions below predate this pipeline. Existing RuntimeTest/integration sources still depend on the deleted ArchiveSegmentStore and old collector API; CMake skips those targets while ArchiveSegmentStore.cpp is absent. The current offline harness is documented in PROJECT_STATE.md.

`sCfg` owns `savePath` and `showLogo`; C++ callers use `cfg.sCfg.savePath` and `cfg.sCfg.showLogo`. JSON places both keys under `sCfg`, and prettyPrint groups them there. Defaults remain `../dump/` and true. Top-level JSON keys are no longer read; relative paths still resolve against the working directory.

Runtime configuration no longer exposes maxMsgBytes (JSON maxMessageBytes), archiveSegmentBytes, archiveSegmentRecords, maxSpoolBytes, pinThreads, streamUrls, snapshotUrls or spoolBudget. Client and SnapshotSrv always use URLFactory. Unknown JSON keys remain ignored. Legacy integration fixtures using URL overrides require revision before reuse; the ClientBenchmark friend sets its private loopback URL directly without a production override API.

## Structure

Current data flow: Client ? SRB ? QueueFeeder ? TradeQueue/DepthQueue ? DataCollector ? DataWriter. Clients run only for configured streams; rotation temporarily adds a second client sharing the same SRB. DataCollector periodically drains the configured queues, and DataWriter selects JSON, ZIP or Backblaze output.

| Path | Responsibility / Python counterpart |
| --- | --- |
| `bin/Main.cpp`, `bin/winCfg.json` | JSON configuration selected by one required path argument, signal handling and continuous wait / `bin/main_data_sink.py` |
| `data_sink/DataSinkFacade.*` | `BinanceDataSink`, `launchDataSink`, thread lifecycle and errors / `data_sink/data_sink_facade.py` |
| `core/StreamSrv.*` | `StreamService`, up to six downstream controller threads, old/new client threads, direct TQ/DDQ mode changes and queue-owned completion flags and reconnects with fixed startup instruments / `stream_srv.py` |
| `core/Client.*` | `Client`, pinned receive thread, raw feeds, timestamped delivery, non-stream replies consumed in poll before SRB and explicit overruns / `client.py` |
| `core/WebSocket.*` | Custom HTTP upgrade and RFC 6455 parser, fragmentation, UTF-8, ping/pong, masking, close |
| `core/Network.*` | curl TCP/TLS connect-only adapter, HTTP, crypto and SigV4 transport |
| `core/SharedRingBuffer.*` | One SPSC byte ring, msg/ts/cid API, 13-byte framing, masked indices, release/acquire publication, owned receive string, `apSrbIdx(market, streamType)` lane mapping |
| `core/SrbPool.hpp` | One owning map of configured SRBs keyed by apSrbIdx and getSrb(market, streamType); owned by BinanceDataSink and shared with the workers |
| `core/QueuePool.hpp` | QueuePool: one owning queueLookup map of configured DepthQueue/TradeQueue variants and getQueue, saving scope only |
| `core/QueueFeeder.hpp`, `core/QueueFeeder.cpp` | Header declares the constructor, run() and three borrowed references using forward declarations; source defines the constructor and run(), including affinity, bounded round-robin transfer and shutdown draining / Python `_drain_client_srb` |
| `core/TradeQueue.*`, `core/DifferenceDepthQueue.*` | Python strategies and equality predicates, mutex-protected mode changes/put/reads, atomic didWsSwitch and owned accepted payloads / `trade_queue.py`, `difference_depth_queue.py` |
| `core/DataCollector.hpp`, `core/DataCollector.cpp` | Periodic queue draining, per-instrument JSON arrays and direct DataWriter calls; final drain after feeder completion / simplified Python DataArchiver grouping |
| `core/QMsg.hpp` | Owned raw JSON plus compatible receive timestamp |
| `core/DataWriter.*` | Python `DataWriter` methods; exclusive files, retries, fallback and incremental `ArchiveOutput` |
| `core/ZipWriter.*` | ZIP64, DEFLATE level 9, CRC and central directory |
| `cloud_storage_clients/S3Client.*` | Backblaze endpoint, signed PUT, bounded multipart and abort |
| `core/SnapshotSrv.*` | Periodic snapshots, midnight alignment and `_rq`/`_rc` / `snapshot_srv.py` |
| `core/EmergencySender.*` | ZIP spool directory creation, upload/retry, deletion after success and restart recovery / `emergency_sender.py` |
| `core/URLFactory.*`, `core/Logo.hpp` | Original URLs and banner |
| `enums/` | Original enums/configuration names plus `RuntimeCfg` and JSON loader |
| `utils/FileUtils.*`, `utils/Runtime.*` | Archive basenames, timestamps, affinity, JSON helpers and failure propagation |
| `utils/TimeUtils.hpp` | getUtcIsoTimestamp(): current UTC time formatted as YYYY-MM-DDTHH:MM:SS.sssZ for Client startup output |
| `test/test/URLFactoryTest.cpp` | Existing nine URL assertions |
| `test/test/srbManualTest.cpp` | Standalone main with five synthetic hardcoded trades, explicit SRB putNowait calls and FIFO readback of JSON/epoch-nanosecond timestamps/CIDs; optional SrbManualTest target and srbManualTest CTest/Release CLion run configuration |
| `core/Exceptions.hpp` | Source-compatible `ClassInstancesAmountLimitException` for both queue registries |
| `test/test/TradeQueueTest.cpp` | 17 adapted Python `TestTradeQueue` cases in source order, including exact input strings |
| `test/test/DepthQueueTest.cpp` | 26 adapted Python `TestDifferenceDepthQueue` cases in source order, including the 129-message fixture and 1,000-run benchmark |
| `test/test/QueueTestSupport.hpp` | Independent JSON formatting/expected-output helpers and named test runner; no added framework |
| `test/test/RuntimeTest.cpp` | Configuration, writer/spool and transport harness; timed sink runner for IntegrationTest |
| `test/test/SrbTest.cpp`, `test/test/CollectorTest.cpp` | Byte-ring ownership/concurrency/allocation checks, latency measurement and collector/filter/writer tests, linked into RuntimeTest |
| `test/benchmark/ClientBenchmark.cpp` | Standalone ClientBenchmark executable with a C++ loopback WebSocket benchmark: 10 million prepared trade messages into an undrained SRB; verification after timing |
| `test/benchmark/SrbBenchmark.cpp` | Standalone `SrbBenchmark` target / `srbBenchmark` CTest and CLion run configuration; 100 hardcoded synthetic Spot trade JSONs, one complete message per source line, timing only 100 production SRB puts per sample |
| `test/test/IntegrationTest.py` | Local WSS/HTTP fixture, ZIP readers, signature verifier and persistence checks |
| `test/test/ArchiveUploadTest.py` | Local S3 regression using RuntimeTest: Python names, collisions, rotation, local output, RAM ZIPs, retries, recovery, snapshots and multipart (historical suite) |
| `cmake/Dependencies.cmake` | Version/hash-pinned curl, zlib and simdjson from direct codeload.github.com archives; downloads remain in build output |

## Ownership and API

Worker shutdown is coordinated by BinanceDataSink: requestStop() signals the shared stopFlag, while stop() also joins workers and signals collectorStopFlag only after QueueFeeder has finished. Calling requestStop() alone does not finish the collector shutdown. SnapshotSrv and EmergencySender expose only run() after construction and borrow the shared flag through a const reference, like DataCollector with its separate flag. StreamService retains a mutable reference to signal worker failures. QueueFeeder exits after configured producers finish and their SRBs are empty; the two pools have no worker stop API.

Lane indices 0–2 are Spot/USD-M/COIN-M trades; 3–5 are their depth feeds. `SrbPool` owns only configured SRBs in its srbs map keyed by these indices. getSrb resolves the existing market/stream mapping. bin/winCfg.json assigns ingress logical CPUs 14, 0, 12, 6, 2 and 4 in lane order and downstream CPU 10; bin/LinuxCfg.json assigns receive CPU 1 for every entry and downstream CPU 0. Both CPU settings are required in JSON. Only configured rings are allocated at construction (16 MiB each by default: 16 MiB for Spot/Trade, 32 MiB for one market with both streams). Only configured lanes start clients and are polled by QueueFeeder. Thread pinning is unconditional; every configured CPU ID must be available or startup fails. JSON `sCfg.ingressCpus` and `sCfg.downstreamCpu` supply the required CPU mapping.

Every ingress byte ring has one serialized producer endpoint and QueueFeeder as its sole consumer. Old/new client threads share that endpoint under their streamLoop mutex. The SRB exposes putNowait(msg, ts, cid) and getNowait(msg, ts, cid), with output references for the latter. It carries only WebSocket messages, without control records or connection counters. The collector copies out one record, runs TQ/DDQ and immediately materializes accepted results through getNowait before reusing its receive string. An owning std::deque, mutex and condition variable connect it to the archive worker; I/O runs outside the mutex. There are no batches or recycle/completion queues. The collector busy-polls; the archive deque is intentionally unbounded in v1. See IMPLEMENTATION.md for memory and shutdown contracts.

`BinanceDataSink(cfg).run()` starts threads and returns. `requestStop()` signals; `stop()` joins workers and propagates the first failure. EmergencySender borrows the same atomic stopFlag as the other services. A stop request cancels emergency recovery immediately; the sink joins its thread after ingress, snapshot and collector workers. `launchDataSink` returns an owning `unique_ptr`.

EmergencySender creates savePath/spool and accepts a const configuration reference at construction. Emergency ZIP writes have no application byte budget or shared reservation counter. Recovery deletes each completed ZIP only after a successful upload.

The sink constructor prints the optional logo and `DataSinkCfg::prettyPrint()` before worker startup. The printed effective configuration includes instruments, timing, save settings and runtime limits; blob parameters are omitted. `Client::run/close` print market/stream Starting/Closing; Starting also includes the configured CPU and current UTC timestamp as YYYY-MM-DDTHH:MM:SS.sssZ. `StreamService` prints rotation start and success after TQ/DDQ reports didWsSwitch and the old client closes. Production console messages use direct `std::cout` with a newline, without a logger, prefixes, levels or application-level output locking. StreamService writes no continuity JSONL files.

BinanceDataSink owns QueuePool and SrbPool and lends them to its workers. Each pool has one owning map, populated only for markets with pairs and selected streams. queueLookup maps (market, streamType) to concrete DepthQueue/TradeQueue variants; getQueue returns the entry or nullptr. srbs maps apSrbIdx to SRB; getSrb is used only for configured entries. Map nodes preserve object addresses for the pool lifetime. StreamService starts controllers from queueLookup, QueueFeeder drains the same entries, and DataCollector visits them by reference. Shutdown closes only existing rings. Queue predicates, pair counts, locking and final draining remain unchanged. No new classes or structs were introduced.

Stream and snapshot instruments remain fixed for the lifetime of the sink. The service/client subscription update APIs and command queues are removed; the original queue compatibility methods and command enum remain without a runtime subscription-change caller. Reconnect immediately replaces the client with the same CID and preserves the filter state. Client::poll ignores successful replies and throws on server shutdown, rejection or malformed non-stream JSON; StreamService handles these exceptions like connection failures. Rotation calls setSwitchingWsMode before starting the candidate thread and consumes didWsSwitch after Python equality. The setter takes the queue mutex and returns after changing the strategy. There is no wait for an empty ring or collector acknowledgement; older pending records are processed by the current strategy. See IMPLEMENTATION.md for the boolean-CID boundary limitation.

StreamService serializes rotations with overlapLock. Each lane keeps a deadline only for starting the next rotation while newCli is absent. Once the candidate starts, both clients remain active until the queue publishes didWsSwitch, shutdown is requested or a client fails; overlap has no time limit. A local closeClient helper suppresses close errors only during reconnect cleanup and normal shutdown; closing the old client at cutover retains failure propagation.

This repository supports saving only: JSON, ZIP and Backblaze. ListenerQueuePool, shared listener output, DataListenerFacade, Observer and stream/snapshot callbacks are absent. The former listen_only_for_test_purposes configuration value is rejected. SnapshotSrv always uses DataWriter. Listener work belongs in a separate repository.

`DataWriter` exposes `saveData`, `writeToJson`, `writeToZip`, `sendZippedJson`, `stop` and bounded-file upload. `ArchiveOutput` adds incremental output. `InstrumentMatrix` provides `getPairs`, `getMarkets`, `addPair`, `removePair`. `BlobConnParams::loadEnvironment` reads the original four variable names without logging their values.

For Backblaze, the archive worker retains per-instrument JSON in RAM until the existing time/byte/record boundary, then compresses and uploads one ZIP at a time. SnapshotSrv also uses direct RAM ZIP uploads. DataWriter compresses once and reuses the bytes through five upload attempts; only exhaustion writes the ZIP under `savePath/spool`. Successful primary uploads create no local files. S3Client shares single/multipart upload logic for memory and files. EmergencySender waits `emergencyRetryIntervalS` before each recovery pass, including startup, and removes each ZIP after a successful upload. It also recovers older ZIP names without requiring a sidecar. The byte-ring redesign preserves the worker topology while replacing slab ownership with owning strings in the collector archive deque. No crash-time RAM dump is provided; primary retries occupy the archive/snapshot worker and can delay shutdown. See IMPLEMENTATION.md for memory and backpressure limits.

Archive names end at the Python UTC timestamp; session IDs, window/part counters, manifests and upload metadata logs are removed. Segment state retains only output/data, record/byte counts and filename. The last filename remains after closing so another archive for the same key in that second fails explicitly. Rotation schedules the next flush from completion time, as in Python.

`DataSinkCfg::fromFile` optionally reads the JSON `blobConnParamsEnv` into blob parameters, resolving relative paths against the configuration directory. File values override process variables without modifying them; explicit JSON endpoint/bucket values override the file. Missing or malformed selected files fail loading without exposing their contents. Backblaze validation adds HTTPS to bare B2 S3 hostnames. `RuntimeTest` covers file parsing, precedence, validation and secret omission; its `--check-config` mode checks a supplied configuration without network requests.

Queue registries are mutex-protected. `clearInstances()` forgets registrations even while objects remain alive, matching Python; destruction removes only that object's registration. Both filters own their accepted-message deques and expose no globalQueue argument or srb pointer. Production ingress rings belong to SrbPool. DDQ grants its test class friendship to inspect the original comparison windows without exposing the strategy publicly.

## Build

After argument validation, Main.cpp prints the Intel compiler version from __INTEL_LLVM_COMPILER, optimization status from __OPTIMIZE__, assertion status from NDEBUG and, on Windows, CRT mode from _DEBUG. These describe the compilation of Main.cpp, not an inferred CMake profile or exact optimization level. Output uses direct std::cout with no helper types or build-injected labels.

The shared UnhumanBinanceDataProcessor, srbBenchmark and ClientBenchmark run configurations select Release and build their matching target before launch. The application explicitly runs from bin/ so sCfg.savePath=../dump/ resolves to the repository dump directory. Debug remains available for deliberate debugging and offline test runs; the local All CTest configuration currently selects Debug, including both benchmarks. Performance comparisons should use the dedicated Release benchmark configurations.

The generated Release commands use /O3 /QxHost for all application/test sources, /MD and nonincremental linking, without /Od, /RTC1 or debug link flags. Dependency libraries use their normal /O2 Release options and the same /MD runtime; they do not inherit the project's /O3 /QxHost options. Debug consistently uses /Od, /RTC1 and /MDd. Benchmark/test targets additionally keep /WX and /UNDEBUG. Plain single-configuration CMake without an explicit build type still defaults to Debug; shared CLion profiles select their type explicitly.

`srbBenchmark` runs the `SrbBenchmark` target in Release through `.run/SrbBenchmark.run.xml`. It uses the production 16 MiB SRB, 1,000 warmup rounds and 10,000 measured rounds of the same 100 distinct combined-stream trade messages. Each round starts with an empty ring; the ring positions keep advancing, including wraparound. Two `steady_clock` reads bracket the 100-put loop. Draining, allocation, sorting and console output are outside timing. Output gives minimum, upper median and p99 in nanoseconds for the entire 100-message burst. There is no concurrent reader, network, parsing or per-message clock call; messages and metadata are synthetic, fixed input. Timer overhead, loop overhead, OS scheduling and cache state affect results; nanosecond units do not imply nanosecond accuracy. Use Release without a debugger.

Build with `cmake --build build/cli --config Release --target SrbBenchmark`, then run `ctest --test-dir build/cli -C Release -R '^srbBenchmark$' -V --no-tests=error` after configuring with `BUILD_TESTING=ON`. While `core/ArchiveSegmentStore.cpp` is absent, `cmake/Tests.cmake` reports and skips the legacy runtime/integration section; URL, queue, SRB benchmark and ClientBenchmark targets remain available.

Shared CLion profiles in `.idea/cmake.xml` explicitly enable `BUILD_TESTING=ON` in both Debug and Release. Compiler overrides use the same absolute Intel 2025.3 icx-cl.exe path as FILEPATH values, avoiding repeated compiler-cache resets that discard BUILD_TESTING and the Release build type. Build the test targets before invoking CTest; CTest itself does not compile executables. The native build directories are `build/clion-debug` and `build/clion-release`, independent of `build/cli`. If build.ninja is missing after an interrupted configuration or cache reset, finish CMake configuration before building (Reload CMake Project in CLion); the build command alone does not create it.

The shared `.run/ClientBenchmark.run.xml` configuration runs the standalone `ClientBenchmark` target without arguments, selects Release and builds the target before launch. The target is available with BUILD_TESTING=ON independently of the skipped legacy RuntimeTest section. Select `ClientBenchmark` in the CLion run menu and use Run for timing.

The root `.clang-format` applies to C++ sources and `.hpp` headers, with four-space indentation and `ColumnLimit: 120`. Short signatures and template argument lists stay compact using `BinPackParameters: OnePerLine`; multiline signatures place one parameter per line between separate parenthesis lines. `MaxEmptyLinesToKeep: 2` preserves two empty lines after includes when present; it cannot insert them automatically and also permits two empty lines elsewhere. Constructor initializer lists use a colon directly after the signature, then one initializer per line with four-space indentation; long initializers still wrap at 120 columns. Function braces remain attached. Access labels (`public:`, `private:`, `protected:`) are indented one level inside the class, with members one further level deeper (`IndentAccessModifiers: true`). `.editorconfig` sets the editor line length to 120. Local CLion project code style also sets right and soft margins to 120; these IDE settings are ignored by Git. Local CLion formatter executable settings must point to `clang-format.exe`, not the style file.

One Intel C/C++ toolchain and one application target, with Debug and Release profiles. `BUILD_TESTING=ON` adds `URLFactoryTest`, `RuntimeTest`, `TradeQueueTest`, `DifferenceDepthQueueTest` and two Python CTest entries (ArchiveUploadTest and IntegrationTest). IntegrationTest invokes the timed sink runner in RuntimeTest, not the no-argument application. The 45 queue cases are individually registered as `TestTradeQueue::test_*` and `TestDifferenceDepthQueue::test_*`; CTest dependencies preserve source order even with parallel scheduling. Each queue executable also runs its full ordered suite without arguments, or one original method name supplied as its argument. Assertions stay active in Release. The CLion application runs from `bin/` with `winCfg.json` as its required configuration path argument. CLI output remains `build/cli`. Linux branches were not built in this Windows session.

The C++ configuration member is `DataSinkCfg::sCfg`; JSON retains the `sCfg` object and the `ingressCpus` key mapped to `sCfg::cliCpus`. The transport configuration uses JSON `sCfg.srbCapacityBytes` (required; the supplied JSON uses 16 MiB per lane) with no separate message-size limit. The ring capacity remains a power of two between 16 bytes and 4 GiB, matching its internal 32-bit payload length. Removed slab/batch/drain settings fail loading. The sink exposes no status report or receive/byte/accepted/overrun counters. Buffer exhaustion still fails explicitly.

`ClientBenchmark` is registered in CTest under the same name, so CLion's `All CTest` includes it. It has a 600-second timeout and runs without other concurrent CTest entries. It prepares 10 million unique 224-byte JSON trade payloads and their WebSocket frames, performs a 100,000-message warmup, then measures three runs with a 4 GiB SRB and no concurrent consumer. The test-only `ClientBenchmark` friend observes SRB publication position from the benchmark thread while the pinned Client worker receives to detect the final successful put without instrumenting production message handling. Full payload/order/timestamp/CID/count verification happens after timing. See IMPLEMENTATION.md for scope, memory requirements and invocation.

## TradeQueue transport argument removal - 2026-11-19

TradeQueue accepts only market; its unused pairsAmount field and pairsN constructor argument are removed by user request. The no-op updatePairsN method remains for compatibility. Its unused srb field and globalQueue argument were also removed by user request. DepthQueue also has no srb field or globalQueue argument. The TradeQueue pointer-identity test is removed, and three local-queue tests no longer construct or inspect an unrelated global queue. This is an explicit exception to exact Python test preservation: 17 TradeQueue cases remain, with existing names, relative order and message/filter assertions preserved. Production ingress remains owned by SrbPool.

TradeQueue declares getMarket, empty, qsize, clear and close in its header and defines them in TradeQueue.cpp. Locking and behavior are unchanged.

## DepthQueue transport argument removal - 2026-11-19

DepthQueue accepts market and pairsN and has no srb field or globalQueue argument. Unlike TradeQueue, it still needs pairsAmount for its comparison windows. The unused pointer-identity test is removed; three local-queue cases retain their fixtures and behavior assertions without the unrelated global queue. This user-requested exception to exact Python test preservation leaves 26 DepthQueue cases in their original relative order and with their original names. Production SRBs remain in SrbPool.

DepthQueue declares market, empty, qsize and close in DepthQueue.hpp and defines them in DepthQueue.cpp. Signatures, nodiscard attributes and mutex protection are unchanged.
