# Working rules

Prefix WebSocket lifecycle console messages with the current UTC ISO 8601 timestamp including milliseconds, using getUtcIsoTs and direct std::cout.

This project is a C++ Binance data sink. It supports saving only; the listener belongs in a separate repository.
The current CMake target requests C++26.
Python reference: `C:\Users\daniel\PycharmProjects\Binance-Data-Processor\binance_data_processor`.
Do not modify the Python project as part of porting unless explicitly asked.

## Before making changes

1. Read the relevant sections of [MAP.md](MAP.md) and verify them against the current code.
2. Check `git status --short` and the current code; preserve the user's changes.
3. When porting or changing Python-compatible behavior, read the corresponding Python module. Port only the agreed stage.

## Naming and simplicity

- Types, classes, structs, enums, enum members and C++ filenames use `PascalCase`.
- Variables, fields, parameters, functions and methods use `camelCase`.
- Ported variable names must match Python 1:1 except for the conversion to camelCase/PascalCase. Do not introduce synonyms or new abbreviations: `stream_type` → `streamType`, `blob_conn_params` → `blobConnParams`, `usd_m_futures` → `usdMFutures`.
- Preserve source type names. Approved exceptions: `InstrumentsMatrix` → `InstrumentMatrix`, `SaveTarget` → `SaveTargetEnum`, `CmdReg` → `CmdRegEnum`.
- User-specified directory names, `main`, standard CMake names and `FLAGS_INTEL` are exceptions to the naming convention.
- Keep regression tests and their support headers in `test/test/`, and `SrbBenchmark.cpp` and `ClientBenchmark.cpp` in `test/benchmark/`.
- Keep the user-requested filename `test/test/srbManualTest.cpp`; its optional CMake target is `SrbManualTest` and its CLion run configuration is `srbManualTest` (Release).
- Queue regression test methods retain the exact Python `test_*` names, including existing typos. Preserve the adapted 17 TradeQueue and 26 DepthQueue cases, declaration/execution order, input strings, operations and assertions; do not normalize or repair the reference scenarios while porting. Other test identifiers use the normal casing rules.
- Write the simplest code that meets the requirements. Add complexity only for a justified performance improvement; validate significant optimizations with measurements.
- Write all code without comments: good code explains itself through clear names and structure. The only permitted comments are `TODO` notes identifying unfinished work. This rule also applies to build scripts and configuration code; keep explanations in project documentation instead.
- Do not add frameworks, abstraction layers, dependencies or extra build variants without a current need.
- Identifier casing changes must not alter transport codes, time units, protocol values or data formats.
- Keep project documentation in English.
- Keep each hardcoded message in `test/benchmark/SrbBenchmark.cpp` on one source line, exempt from the 120-character column limit.
- Use direct `std::cout` for console messages. Do not reintroduce a logger wrapper or continuity event files.
- Startup compiler/version, optimization, assertion and Windows CRT information comes from compilation macros. Do not label these properties as a detected CMake Debug/Release profile or infer the profile from NDEBUG alone.
- Use the repository `.clang-format` for C++ formatting: four spaces per indentation level (no literal tabs), attached opening braces and a 120-character column limit. Signatures that fit stay on one line; multiline signatures use one parameter per line between separate opening and closing parenthesis lines. Use `BinPackParameters: OnePerLine` so short template argument lists such as `std::array<int, 6>` stay compact. Keep two empty lines between the final include and the remaining code; clang-format preserves existing spacing up to two empty lines but does not insert this separation automatically. Constructor initializer lists use a colon directly after the signature, then one initializer per line with four-space indentation; long initializers still wrap at 120 columns. Function braces remain attached. Access labels (`public:`, `private:`, `protected:`) are indented one level inside the class, with members one further level deeper (`IndentAccessModifiers: true`). Naming remains governed by the PascalCase/camelCase rules above; clang-format does not rename identifiers.

## Runtime and compatibility

- Preserve the current pipeline and ownership described in MAP.md. Keep two preallocated byte rings (A/B, selected by CID) per configured market/stream, one producer per ring and one consumer. Join the previous producer before handing its ring to another client; do not reset ring positions or producer-owned cached state during handoff. Preserve release/acquire publication and copy payloads before releasing ring space; `volatile` is not thread synchronization.
- Client/SRB `putNowait` must perform no allocation, JSON parsing, clock call, logging, I/O, locking or waiting. Overlapping clients publish to separate SPSC rings without a producer mutex. Receive threads busy-poll and timestamp successful nonempty reads before parsing.
- Keep controller polling simple. Serialize rotations with `overlapLock` until the old client joins, and wait for queue-owned `didWsSwitch` without an overlap deadline. Join both clients before closing both rings. Preserve reconnect CID and queue state, direct mutex-protected strategy changes, and reply handling in `Client::poll`.
- Keep instruments fixed at startup and pools limited to configured entries. Retain per-market pairs/streamTypes and the existing queue compatibility methods. Do not add runtime subscription APIs, listener support, transport control records, connection counters, collector acknowledgements or drained-ring waits without a new requirement.
- Preserve Python TQ/DDQ equality predicates and raw `@trade` feeds. The architecture bundle under `binance_architecture_v0_2/` is background material; its replaced transport and predicate proposals are not instructions to restore them.
- Keep `TradeQueue(market)` and `DepthQueue(market, pairsN)` free of SRB pointers and transport constructor arguments. TradeQueue's no-op `updatePairsN` stays; DepthQueue still needs its pair count. The removed pointer-identity tests and unrelated global-queue fixtures are approved exceptions to exact Python test preservation.
- Keep TradeQueue `getMarket`, `empty`, `qsize`, `clear`, `close` and DepthQueue `market`, `empty`, `qsize`, `close` defined in their `.cpp` files, with declarations in their headers.
- QueueFeeder compares available A/B head receive timestamps in unrounded nanoseconds. Above a 50 ms difference it consumes the older head; within that tolerance it alternates one record at a time. It preserves each ring's FIFO and consumes an available side without waiting for an empty peer. Each configured queue initially prefers A and retains its next-ring preference across passes. It transfers at most 64 records total per configured queue per pass. This approximate alignment is not a global timestamp sort or a synchronization guarantee; preserve the existing TQ/DQ predicates. DataCollector borrows only cfg, queuePool and its stop flag, exposes `run()`, periodically drains queues and calls DataWriter directly. Keep queue operations under the existing mutex and saving outside it. Do not add an archive worker, transfer queue or size-based rotation.
- BinanceDataSink owns shutdown: `requestStop()` signals; `stop()` joins producers and QueueFeeder before signaling the collector's final drain. SnapshotSrv and EmergencySender observe the shared flag by const reference and expose `run()`; do not add stop wrappers that mutate it. StreamService retains mutable flag access for failure propagation.
- Keep thread pinning unconditional and URLs in URLFactory. Do not add configurable message/archive byte limits, spool budgets or URL overrides without a new requirement. Retain SRB capacity checks, protocol limits and explicit failures on ingress exhaustion or filesystem errors.
- Keep REST symbol uppercasing local to URLFactory. Preserve configured lowercase pairs, WebSocket names, timestamp provenance and units.
- Backblaze uses RAM ZIP uploads with emergency disk fallback only after exhausted retries. Delete spool files only after successful recovery. Do not add crash-time memory dumps, session/part suffixes, manifests or archive metadata logs. Preserve Python archive basenames and explicit same-second collision rejection.
- Keep one Intel toolchain and one application target with Debug/Release profiles. Preserve `/Qopt-streaming-stores:never`; significant performance changes require measurements. Keep application and benchmark CLion configurations in Release, with Debug available for deliberate debugging and tests.

## Configuration and secrets

- Main requires one JSON configuration path argument on Windows and Linux; wrong argument counts print usage and return 1. The shared application run configuration uses `bin/` and `winCfg.json`. CPU mappings come from JSON, not platform defaults. For the established c8ine.xlarge topology, downstream CPU 0 and receive CPU 1 are on different physical cores; CPUs 2/3 are their SMT siblings.
- Keep the case-sensitive JSON keys `sCfg` and `blobConnParamsEnv`. Required settings are `srbCapacityBytes`, `connTimeOutS`, `uploadRetryIntervalS`, `emergencyRetryIntervalS`, `downstreamCpu` and six `ingressCpus` values. Zero-initialized storage is not an application default; programmatic callers must initialize these fields.
- Keep credential-file and process-environment parsing in BlobConnParams. Resolve credential paths against the JSON directory and preserve explicit JSON overrides, file values and environment fallback. Do not copy secrets into source, documentation or logs.
- Keep `DataSinkCfg::sourcePath` as absolute-path display metadata, not a JSON setting. Display null for an empty programmatic source path.

## Verification and documentation

- Build and run relevant tests for code changes; check Debug and Release for CMake changes. For URLFactory changes, enable `BUILD_TESTING` and run its CTest entry in both profiles. Available targets and skipped integration tests are listed in MAP.md.
- Queue changes require checks for ordering, full/empty rings, wraparound, lost/duplicate records and shutdown with pending data. Do not add tests that merely repeat plain struct declarations.
- For documentation-only changes, check links, factual consistency and `git diff --check`; rebuilding is unnecessary.
- Update MAP.md only when module responsibilities or runtime contracts change. Update this file only when lasting working rules change. Edit existing sections instead of appending dated change logs or superseding instructions. Keep task progress and validation reports in the task response or commit/PR description; do not create replacement state/history documents.
- Report what verification actually establishes. A successful launch or isolated benchmark does not validate the full sink, live rotation or cloud persistence.
