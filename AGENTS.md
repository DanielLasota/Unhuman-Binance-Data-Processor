# Working rules

Prefix WebSocket lifecycle console messages with the current UTC ISO 8601 timestamp including milliseconds, using getUtcIsoTs and direct std::cout.

This project is a C++ Binance data sink implementing the v0.2 FIXED-7 baseline. It supports saving only; the listener belongs in a separate repository.
The current CMake target requests C++26.
Python reference: `C:\Users\daniel\PycharmProjects\Binance-Data-Processor\binance_data_processor`.
Do not modify the Python project as part of porting unless explicitly asked.

## Before making changes

1. Read [PROJECT_STATE.md](PROJECT_STATE.md) and the relevant sections of [MAP.md](MAP.md).
2. Check `git status --short` and the current code; preserve the user's changes.
3. Read the corresponding Python module. Port only the agreed stage.

## Naming and simplicity

- Types, classes, structs, enums, enum members and C++ filenames use `PascalCase`.
- Variables, fields, parameters, functions and methods use `camelCase`.
- Ported variable names must match Python 1:1 except for the conversion to camelCase/PascalCase. Do not introduce synonyms or new abbreviations: `stream_type` → `streamType`, `blob_conn_params` → `blobConnParams`, `usd_m_futures` → `usdMFutures`.
- Preserve source type names. Approved exceptions: `InstrumentsMatrix` → `InstrumentMatrix`, `SaveTarget` → `SaveTargetEnum`, `CmdReg` → `CmdRegEnum`.
- User-specified directory names, `main`, standard CMake names and `FLAGS_INTEL` are exceptions to the naming convention.
- Keep regression tests and their support headers in `test/test/`, and `SrbBenchmark.cpp` and `ClientBenchmark.cpp` in `test/benchmark/`.
- Keep the user-requested filename `test/test/srbManualTest.cpp`; its optional CMake target is `SrbManualTest` and its CLion run configuration is `srbManualTest` (Release).
- Queue regression test methods retain the exact Python `test_*` names, including existing typos. Preserve the source test count, declaration/execution order, input strings, operations and assertions; do not normalize or repair the reference scenarios while porting. Other test identifiers use the normal casing rules.
- Write the simplest code that meets the requirements. Add complexity only for a justified performance improvement; validate significant optimizations with measurements.
- Write all code without comments: good code explains itself through clear names and structure. The only permitted comments are `TODO` notes identifying unfinished work. This rule also applies to build scripts and configuration code; keep explanations in project documentation instead.
- Do not add frameworks, abstraction layers, dependencies or extra build variants without a current need.
- Identifier casing changes must not alter transport codes, time units, protocol values or data formats.
- Keep project documentation in English.
- Keep each hardcoded message in `test/benchmark/SrbBenchmark.cpp` on one source line, exempt from the 120-character column limit.
- Use direct `std::cout` for console messages. Do not reintroduce a logger wrapper or continuity event files.
- Startup compiler/version, optimization, assertion and Windows CRT information comes from compilation macros. Do not label these properties as a detected CMake Debug/Release profile or infer the profile from NDEBUG alone.
- Use the repository `.clang-format` for C++ formatting: four spaces per indentation level (no literal tabs), attached opening braces and a 120-character column limit. Signatures that fit stay on one line; multiline signatures use one parameter per line between separate opening and closing parenthesis lines. Use `BinPackParameters: OnePerLine` so short template argument lists such as `std::array<int, 6>` stay compact. Keep two empty lines between the final include and the remaining code; clang-format preserves existing spacing up to two empty lines but does not insert this separation automatically. Constructor initializer lists use a colon directly after the signature, then one initializer per line with four-space indentation; long initializers still wrap at 120 columns. Function braces remain attached. Access labels (`public:`, `private:`, `protected:`) are indented one level inside the class, with members one further level deeper (`IndentAccessModifiers: true`). Naming remains governed by the PascalCase/camelCase rules above; clang-format does not rename identifiers.

## Threads and performance

- Client receive threads busy-poll without sleep or yield. WebSocket samples epochNs only after a successful nonempty curl_easy_recv, before parsing or producer locking, and shares that timestamp across messages completed by that read. This is application post-TLS receive time, not a kernel or NIC timestamp.

- Keep streamLoop polling simple: sleep 100 ms without newCli and 1 ms while newCli exists, using the existing client pointer without extra state or configuration.

- Keep worker shutdown coordination in BinanceDataSink: requestStop() signals and stop() joins workers in pipeline order. SnapshotSrv and EmergencySender expose run() and observe the shared stopFlag through const references; do not add service stop() wrappers that set the shared flag. StreamService retains mutable flag access for failure propagation. QueueFeeder finishes by draining configured SRBs after producer completion, and DataCollector uses its separate flag for the final drain.

- Current pipeline: QueueFeeder transfers SRB records to the existing owning queues, with a per-queue limit of 64. DataCollector runs on its own facade thread and collects queued messages every cfg.time.fileDurationSeconds, grouping JSON arrays by market, stream type and pair before calling DataWriter directly. Keep its constructor to cfg, queuePool and stopFlag references and its public API to run(). Use the existing queue mutex for producer and consumer methods. The facade signals collectorStopFlag only after joining QueueFeeder, so the collector performs a final drain. No extra archive worker, transfer queue, SRB consumer, size-based rotation or runtime subscription API belongs to this stage. Earlier collector/archive-worker descriptions below are historical and are superseded by this periodic collector contract.

- StreamService and up to six streamLoop controller threads run on cfg.sCfg.downstreamCpu. Each Client owns its receive thread, pinned to cfg.sCfg.cliCpus for its market/stream; oldCli and newCli share that CPU. Keep overlapLock held from candidate creation until the old client joins, allowing only one AssetParams to overlap at a time. Overlap has no time limit: wait for queue.didWsSwitch, while retaining shutdown and client-failure handling; do not restore wsOverlapS or an overlap deadline. Each streamLoop owns one mutex shared by its clients, held only around the SRB write in the receive callback, outside Client/SRB putNowait. Join both clients before closing their SRB. Do not put socket polling, connection work or queue strategy changes under that producer mutex.

- The intended design uses threads and SRB/SPSC queues. Each ring has one consumer and one serialized producer endpoint. During overlap, two client threads use the same endpoint under the streamLoop mutex; same-CPU affinity alone does not serialize a complete write.
- Synchronize data visibility with atomics and appropriate memory ordering; `volatile` is not synchronization. Optimization flags do not fix data races.
- Do not force non-temporal stores in queues without analyzing data publication and required fences. The current policy is `/Qopt-streaming-stores:never`.
- Keep one Intel C/C++ toolchain and one application executable/run configuration. Debug and Release are two build profiles of that same program. Optional `URLFactoryTest`, `RuntimeTest`, `TradeQueueTest`, `DifferenceDepthQueueTest`, `SrbBenchmark` and `ClientBenchmark` executables are enabled with `BUILD_TESTING`. Do not add a separate “nuclear” variant.
- When changing queues, check ordering, full/empty buffers, wraparound, dropped or duplicated records, and shutdown with pending data.
- Do not copy secrets from Python or `.env` files into source code, documentation or logs.
- Architecture reference: `binance_architecture_v0_2/DECISIONS.md`. The user's explicit Python TQ/DDQ equality requirement overrides its proposed replacement predicates. Do not replace those predicates or raw `@trade` feeds without a new user instruction.
- Each streamLoop manages old and new client threads sharing one SRB per market/stream lane. Use one preallocated byte ring with power-of-two masking, no batches, slabs, recycle/completion queues or secondary SPSC implementation. Preserve release/acquire publication and release ring space only after copying the message to consumer-owned memory.
- Stream and snapshot instruments are fixed by the startup configuration. Runtime subscription changes are deferred; do not reintroduce their service/client APIs, command queues or runtime pair-count changes without a new user instruction. Retain the original queue compatibility methods and command enum.
- SRB exposes only putNowait(msg, ts, cid) and getNowait(msg, ts, cid). Keep payload length internal; do not reintroduce transport message/header structs, record kinds, control records or connection counters. BinanceDataSink owns QueuePool and SrbPool, shared by reference with the workers. Each pool has one owning map and constructs only configured market/stream entries before threads start; do not restore six unconditional named instances or add pool base classes. QueuePool stores concrete DepthQueue/TradeQueue variants in queueLookup; SrbPool stores SRBs by apSrbIdx. Only those entries are started, polled and closed. Instruments use per-market pairs and streamTypes (Depth/Trade); omitted markets and empty lists create no workers or queues. Legacy pair arrays select both stream types. SnapshotSrv and its thread exist only when snapshots are enabled and a Depth stream is configured; snapshot requests skip markets without Depth. Do not add Lane, ListenerQueuePool, shared listener output, observer callbacks or a listener facade. Supported save targets are JSON, ZIP and Backblaze. Each streamLoop receives its concrete queue reference, calls setSwitchingWsMode directly and consumes the queue-owned atomic didWsSwitch with release/acquire ordering. One ordinary mutex per queue protects the entire put call and public strategy setters; internal automatic transitions run under the existing put lock without relocking it. DataCollector only forwards messages. Do not add QueueFlags, mode-request flags, collector acknowledgements, waitForCollector, reconnect/reset flags or drained-ring waits. Reconnect preserves the client CID and queue state. Client handles server replies in poll, outside putNowait.
- Keep DataCollector as a simple receive/filter/archive loop. Prefer short, direct code over performance-oriented machinery; defer optimization until requested and measured.
- Client/SRB putNowait must perform no allocation, JSON parsing, clock call, logging, I/O, locking or waiting. Keep SRB code minimal; optimize only after measurements. The collector immediately drains existing TQ/DDQ getNowait before reusing its receive string, then passes owning strings through its mutex-protected deque to the existing archive worker. The collector busy-polls and the archive deque is explicitly unbounded in v1 by user choice.
- Thread pinning is unconditional. Stream and snapshot URLs come directly from URLFactory. Do not reintroduce configurable message/archive byte limits, spool budgets or URL overrides without a new user instruction. Retain SRB capacity checks and WebSocket protocol limits.
- REST snapshot URLs uppercase a local copy of the pair for all markets. Keep configured pairs and WebSocket stream names lowercase; changing the snapshot URL must not mutate InstrumentMatrix or AssetParams.
- Retain explicit failure on exhausted ingress capacity and filesystem write errors. Never report accepted RAM records as committed cloud objects. Keep timestamp provenance and units explicit.
- Backblaze archives are compressed in RAM and uploaded sequentially by the existing archive worker; snapshots use the same writer. Only exhausted upload retries permit saving the completed ZIP to the emergency spool. EmergencySender retries later and removes successfully uploaded files. Preserve client threads and do not add crash-time memory dumps.
- Archive names use the Python basename ending in the UTC timestamp. Do not add session IDs, window/part suffixes, manifest sidecars or archive/upload metadata logs. Explicitly reject a same-second name collision within an archiver instead of overwriting its previous archive.
- Python compatibility, source-specific no-op methods and C++ lifetime differences are documented in `IMPLEMENTATION.md`. Read that contract before changing queues, rotation or archive formats.

- Shared CLion application and benchmark run configurations select Release. The application runs from bin/. Keep Debug available for deliberate debugging and test runs; All CTest uses its own selected profile.

- bin/Main.cpp requires exactly one JSON configuration path argument on Windows and Linux; missing or extra arguments print usage and return 1. The shared CLion Release configuration runs from bin/ with winCfg.json as its argument. Backblaze credentials come from the configured blobConnParamsEnv or process environment, never from source code. CPU mappings must be supplied in JSON; sCfg contains no platform-specific mapping. Windows uses bin/winCfg.json and Linux uses bin/LinuxCfg.json. The earlier hardcoded Linux configuration is historical; any future c8ine.xlarge deployment must explicitly select downstream CPU 0 and receive CPU 1 on different physical cores (CPU 2 shares core 0 and CPU 3 shares core 1).

- Keep pairs and streamTypes together inside each InstrumentMatrix market (spot, usdMFutures, coinMFutures), including Main.cpp initializers. Omitted streamTypes select Depth and Trade; an explicitly empty list disables the market. Legacy JSON pair arrays still select both streams.

- Keep credential-file parsing and process-environment loading in BlobConnParams. DataSinkCfg resolves the credential-file path relative to the JSON configuration and calls loadEnvFile; preserve JSON endpoint/bucket overrides, file values and environment fallback without adding loader types.

- DataSinkCfg stores the absolute configuration file path in sourcePath during fromFile and displays it in prettyPrint (null when empty for programmatic configurations). Keep sourcePath as metadata, not a JSON setting.
- The JSON runtime settings section is named `sCfg` (case-sensitive), mapping to C++ `cfg.sCfg`. Keep the loader, configuration output and current documentation consistent with this key; do not restore the former JSON `runtime` key without a new instruction.
- JSON requires sCfg.srbCapacityBytes, sCfg.connTimeOutS, sCfg.uploadRetryIntervalS, sCfg.emergencyRetryIntervalS, sCfg.downstreamCpu and six sCfg.ingressCpus entries. Preserve these field spellings in the loader and printed configuration. Memory/timeouts have no application defaults; zero-initialize storage for safety and require explicit values. Programmatic callers must initialize their own settings.

## After making changes

Build and run the relevant variants; check both Debug and Release for CMake changes.
For URL factory changes, enable `BUILD_TESTING` and run CTest in Debug and Release as described in `PROJECT_STATE.md`.
Choose verification that exercises behavior; do not add tests that simply repeat declarations of plain structs.
Update the map for structure/contracts, project state for progress/evidence, and this file for lasting rules.
Do not present a scaffold launch as a test of a working sink or queue performance.

## TradeQueue transport argument removal - 2026-11-19

TradeQueue accepts only market; its unused pairsAmount field and pairsN constructor argument are removed by user request. The no-op updatePairsN method remains for compatibility. Its unused srb field and globalQueue argument were also removed by user request. DepthQueue also has no srb field or globalQueue argument. The TradeQueue pointer-identity test is removed, and three local-queue tests no longer construct or inspect an unrelated global queue. This is an explicit exception to exact Python test preservation: 17 TradeQueue cases remain, with existing names, relative order and message/filter assertions preserved. Production ingress remains owned by SrbPool.

Keep TradeQueue getMarket, empty, qsize, clear and close implementations in TradeQueue.cpp, with declarations in TradeQueue.hpp.

## DepthQueue transport argument removal - 2026-11-19

DepthQueue accepts market and pairsN and has no srb field or globalQueue argument. Unlike TradeQueue, it still needs pairsAmount for its comparison windows. The unused pointer-identity test is removed; three local-queue cases retain their fixtures and behavior assertions without the unrelated global queue. This user-requested exception to exact Python test preservation leaves 26 DepthQueue cases in their original relative order and with their original names. Production SRBs remain in SrbPool.

Keep DepthQueue market, empty, qsize and close implementations in DepthQueue.cpp, with declarations in DepthQueue.hpp.
