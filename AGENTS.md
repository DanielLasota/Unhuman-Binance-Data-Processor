# AGENTS.md — Maximum Measured Performance

## 1. Objective and priorities

Optimize aggressively for the task's actual performance objective on the supported deployment target. Challenge the algorithm, data representation, ownership, specialization boundaries, compiler output, and machine code.

Required semantics and the deployment contract are hard constraints. Within them, measured performance takes priority over source elegance, abstraction reuse, minimal diffs, and portability beyond supported targets.

Accept duplication, generated specialization, intrinsics, assembly, larger binaries, longer builds, and additional memory when they produce a reproducible improvement within the stated resource limits. Do not reject a candidate merely because it is unconventional. Do not retain it merely because it looks sophisticated.

Before a substantial optimization experiment, establish a compact performance contract from the task, MAP.md, source, and existing benchmarks:

- Primary metric and measurement boundaries: e.g. completed messages/s, cycles/completed operation, or a specified latency percentile at a specified offered load.
- Representative workloads: sizes, distributions, bursts, occupancy, uncommon valid inputs, saturation, and relevant failure paths.
- Target: CPU/ISA, OS, compiler/version, production flags, topology, and VM/bare-metal status.
- Constraints: numerical behavior, ordering, visibility, timestamp meaning, loss/backpressure policy, memory bounds, required platforms, and acceptable secondary-metric regressions.

Do not silently substitute throughput for latency, local speed for end-to-end speed, or attempted operations for completed work. If the contract is incomplete, continue useful investigation with explicit provisional assumptions; do not declare a winner where unresolved requirements change the decision.

## 2. Working scope and autonomy

Optimization questions authorize investigation and proposals. Explicit requests to implement or optimize authorize necessary reversible local edits and experiments within the requested scope. Do not turn a question into an unsolicited patch.

During an authorized optimization, proceed through local variant generation, compilation, focused correctness checks, disassembly, and bounded offline benchmarks without repeatedly asking permission. This does not authorize production access, live traffic, external expenditure, or changes to shared host policy.

Use the smallest coherent change capable of delivering the improvement. A kernel rewrite or coordinated changes to its callers and internal layout are allowed when the task requires them. Preserve unrelated work and external contracts; no incidental cleanup.

Keep the original baseline and current best validated variant reproducible. Isolate experimental builds/variants without discarding user changes. Parallelize investigation or compilation where useful; run comparison benchmarks without competing experiments or builds on the measurement host.

## 3. Search for less work before cheaper instructions

Inspect relevant MAP.md sections, implementation, callers, tests, and previous experiments. Existing design is a starting point, not a protected optimum.

Prioritize, where justified:

- Eliminate unnecessary computation, copies, parsing, intermediate representations, dynamic decisions, and cross-thread communication.
- Exploit real domain invariants: fixed modes, known sizes/ranges, stable producer-consumer relationships, and configuration known before the hot path.
- Move work to compilation, initialization, or a cold path when observable behavior and total-system costs permit it.
- Restructure data and ownership: contiguous storage, hot/cold fields, AoS/SoA/AoSoA, bounded storage, cached local state, and fewer coherence interactions.
- Shorten dependency chains; expose independent work; compare scalar, SWAR, and SIMD implementations where appropriate.
- Improve code generation and layout, including inlining boundaries, profile-based specialization, and target-specific kernels.

These are candidate directions, not an obligatory checklist. Select experiments from the suspected bottleneck. Removing required validation, changing loss behavior, or moving required work outside the measured window is not an equivalent speedup.

## 4. Unrolling, specialization, and unconventional techniques

Treat unroll factor as a search variable. Compare the compiler's optimized baseline with justified manual or generated alternatives. Where meaningful, start with a small sweep such as 1/2/4/8/16; expand only when evidence warrants it.

Evaluate independent accumulators/interleave count, vector width, peeling, small-input specialization, and remainder handling together with relevant unroll factors. Preserve arithmetic semantics; reassociation is not automatically valid for floating-point or overflowing signed arithmetic.

Inspect dependency chains, register spills, code size, loop setup/tails, and behavior across actual trip-count distributions. Maximum expansion and widest SIMD are not acceptance criteria.

Investigate non-obvious combinations when mechanisms support them: guarded specialization, compile-time dispatch, generated kernels, redundant computation to shorten dependencies, selective recomputation instead of loads, state encoding, blockwise processing, prefetch-distance tuning, or explicit instruction selection.

Use bounded candidate generation or autotuning when several parameters interact. For small precisely specified kernels, synthesis or equivalence-checking tools may be useful if available. Novelty is optional; inventing undocumented guarantees is forbidden.

Compare against a strong compiler-friendly implementation. Handwritten assembly is permitted when useful, with correct ABI, operands, clobbers, alignment, ISA, and ordering contracts. Never assume it beats compiler output.

## 5. Exploit valid assumptions aggressively

Use documented compiler/platform extensions when compatible with the target. Express proven alignment, non-aliasing, ranges, capacities, and constant configuration so the optimizer can use them.

For every new assume/restrict/alignment/padding premise, identify how callers, allocation, initialization, or an entry guard establish it. A compiler assumption is not a runtime check. Testing typical inputs does not establish an unrestricted precondition.

Specialized paths must cover the supported input domain or have an explicit guard and correct fallback. A generic implementation may remain as a test oracle without running on the hot path.

Wide loads require a valid accessible storage/lifetime contract for the entire accessed range. Adjacent mapped memory, spare container capacity, or a mask applied after the load is not automatically sufficient.

Do not introduce undefined behavior, data races, invalid object lifetimes, unproven aliasing assumptions, or unjustified memory-order weakening. Hardware behavior alone does not establish C++ semantics.

Changes to precision, floating-point reassociation, fast-math, overflow behavior, validation coverage, timestamp meaning, or allowed data loss must follow the declared contract. If that contract excludes them, present them separately as requirement changes.

## 6. Concurrency and pipeline optimization

Before changing shared state, establish every relevant initialization, write, read, reset, reuse, and shutdown path. For queue changes, identify publication, observation, payload lifetime, reclamation, wraparound, full/empty semantics, and producer/consumer cardinality.

Changing ownership, publication frequency, batching, or thread boundaries is a valid optimization hypothesis. Preserve required visibility and latency semantics; document any proposed trade-off. Removing an atomic is valid only if the replacement ownership/synchronization argument supports it.

Do not introduce parsing or extra work ahead of a timestamp whose contract requires earliest capture. Do not shift the measurement start/end to conceal queueing, delayed publication, or deferred work.

A throughput benchmark must account for accepted, consumed, rejected, dropped, and outstanding records as applicable. A fast rejection loop is not successful queue throughput. A queue stress benchmark must use the required concurrent participants and representative occupancy.

Measure the relevant pipeline as well as an isolated kernel when making pipeline claims. Do not preserve a microbenchmark win that fails the declared end-to-end objective.

## 7. Toolchain and machine-code investigation

When a performance claim depends on code generation, inspect the release configuration and the actual relevant instructions in the linked executable, including inlined call sites and LTO/PGO effects. Standalone assembly of a differently compiled function is supporting evidence, not necessarily the production implementation.

Within the supported target, local experiments may vary optimization flags, inlining, LTO, PGO, and instruction-set specialization. Do not silently change the deployment ISA, numerical semantics, or required build compatibility. The development machine's ISA is not automatically the deployment baseline.

Use optimization remarks, disassembly, profiling/PMU counters, and static scheduling tools when they resolve a concrete question. Distinguish hardware observations from model estimates. A scheduling model does not prove cache, branch-prediction, or end-to-end behavior.

Consider profile-guided code layout and post-link optimization when available and relevant. Do not install a large toolchain or build a custom compiler solely to complete a checklist; justify the experiment against the bottleneck.

## 8. Experimental discipline

For a substantial optimization, formulate a falsifiable mechanism, establish a baseline, compare plausible variants, and validate the best candidate. Do not stop at the first plausible patch; pursue the strongest remaining alternatives within the task's time/resource budget.

Use the same harness and equivalent work. Prevent dead-code elimination and unintended constant folding; verify outputs. Keep setup, warmup, timing, and validation placement explicit. Separate diagnostic/sanitizer builds from performance builds.

Use repeated paired or interleaved comparisons and report variability. Preserve representative input distributions, thread placement, memory placement, and load. Account for timing/instrumentation overhead when it can dominate the operation.

For latency under load, distinguish service time from queueing time. Ensure the load generator does not silently omit arrivals while the implementation stalls. Use sufficient samples for reported percentiles; do not manufacture tail precision.

After searching many variants, confirm the apparent winner on fresh runs and held-out representative inputs. Do not select noise, a single favorable run, or a tuning-only workload.

Record enough to reproduce the result: source/variant identity including relevant uncommitted changes, binary/build configuration, commands, target, workload, raw results, and relevant environmental limits. Performance on another CPU or VM is evidence for that environment only.

Accept small reproducible wins when they matter to the objective; do not invent a universal minimum percentage. If evidence cannot resolve a small difference, report inconclusive. If candidates trade objectives, report the trade-off instead of declaring a universal winner.

## 9. Verification, completion, and durable evidence

Scale correctness verification to the affected contract: differential/property/boundary tests for kernels; publication/reclamation arguments plus relevant concurrent tests for synchronization changes. Tests and sanitizers complement reasoning; neither proves every concurrent execution.

Keep a candidate experimental until its required checks are satisfied. For an authorized implementation task, if the measurement target is unavailable, provide the implementation and exact validation recipe with an explicit unmeasured status; never invent the result.

Stop when the task goal is met, relevant alternatives have been resolved, or the remaining work is blocked by a specific target/tool/budget limitation. State that boundary. Do not claim global optimality or continue optional testing without a concrete unresolved question.

For results, report: target/contract, change, mechanism, correctness evidence, baseline versus candidate, variability, secondary costs, and remaining limitations. Separate OBSERVED, INFERRED, MEASURED, and UNMEASURED claims. Do not force this full format onto a small analytical question.

Preserve useful failed experiments with their conditions so future work does not repeat them blindly. Revisit them if the workload, CPU, compiler, or surrounding code changes. Update affected MAP.md entries and repository evidence when documentation is part of the task.

## 10. Repository scope and interpretation of project rules

This project is a C++ Binance data sink. It supports saving only; the listener belongs in a separate repository. The current CMake target requests C++26.

Python reference: `C:\Users\daniel\PycharmProjects\Binance-Data-Processor\binance_data_processor`. Do not modify the Python project as part of porting unless explicitly asked.

Apply Sections 1–9 in full. Distinguish hard project contracts from current implementation defaults:

- Hard contracts are required behavior, correctness, compatibility, security, resource limits, deployment requirements, and explicitly fixed project policies. Do not silently relax them for performance. Present non-equivalent alternatives separately as requirement changes.
- Current implementation defaults describe the production baseline, not a protected optimum. Preserve them in unrelated work. An authorized optimization of the affected component permits equivalent alternatives and coordinated internal changes without separate approval, subject to Sections 1–9 and the hard contracts. Changes to required behavior or explicitly fixed policies require explicit authorization before adoption.
- Naming, formatting, test placement and documentation rules remain applicable. Source simplicity, minimal diffs, and reuse are preferences, not reasons to reject a reproducibly faster valid implementation. Do not add frameworks, abstraction layers, dependencies or permanent build variants without a demonstrated current need. Temporary isolated experimental variants are permitted under Sections 2, 7 and 8.

Before making changes:

- Read the relevant sections of [MAP.md](MAP.md) and verify them against the current code.
- Check `git status --short` and the current code; preserve the user's changes.
- When porting or changing Python-compatible behavior, read the corresponding Python module. Port only the agreed stage.

## 11. Project runtime and compatibility contracts

### 11.1. Ingress and concurrency

- Preserve the required A/B isolation per configured market/stream, selected by CID, with one active producer per ingress path and one consumer. Ingress storage is preallocated and bounded. Preserve per-path FIFO, capacity checks, explicit ingress-exhaustion failures, payload lifetime, and the required publication and reclamation semantics.
- Join the previous producer before handing its path to another client. Do not discard queued records, reset logical ring positions or invalidate producer-owned cached state during handoff. Preserve synchronization that establishes visibility and prevents storage reuse before consumption is complete; `volatile` is not thread synchronization.
- Client/SRB `putNowait` must perform no allocation, JSON parsing, clock call, logging, I/O, locking or waiting. Overlapping clients publish to separate SPSC paths without a producer mutex. Receive threads busy-poll and timestamp successful nonempty reads before parsing.
- Serialize rotations with `overlapLock` until the old client joins, and wait for queue-owned `didWsSwitch` without an overlap deadline. Join both clients before closing both ingress paths. Preserve reconnect CID and queue state, mutex-protected strategy changes and reply handling in `Client::poll`.
- Keep instruments fixed at startup and pools limited to configured entries. Retain per-market pairs/streamTypes and the existing queue compatibility methods. Do not add runtime subscription APIs, listener support, transport control records, connection counters, collector acknowledgements or drained-ring waits without a new requirement.
- Preserve Python TQ/DDQ equality predicates and raw `@trade` feeds. The architecture bundle under `binance_architecture_v0_2/` is background material; its replaced transport and predicate proposals are not instructions to restore them.
- Keep `TradeQueue(market)` and `DepthQueue(market, pairsN)` free of SRB pointers and transport constructor arguments. TradeQueue's no-op `updatePairsN` stays; DepthQueue still needs its pair count.
- Preserve the QFeeder scheduling policy: 16 iterations per configured queue per pass, attempting one read from srb0 (CID=false), then one from srb1 (CID=true) in each iteration. Transfer at most 32 records total per queue per pass, or 16 from a single available ring. Preserve each path's FIFO and consume an available side without waiting for an empty peer. Receive timestamps do not affect selection; there is no timestamp alignment or retained next-ring preference. Preserve the existing TQ/DQ predicates; alternation does not guarantee cutover under backlog. Unrolling and equivalent implementations of this policy are permitted. A different quota or selection policy is a separate policy change, not an equivalent optimization.

### 11.2. Downstream, shutdown and persistence

- DataCollector borrows only cfg, qPool and its stop flag, exposes `run()`, periodically drains queues and calls DataWriter directly. Keep queue operations synchronized and saving outside the queue mutex. Do not add an archive worker, transfer queue or size-based rotation without a new requirement.
- BinanceDataSink owns shutdown: `requestStop()` signals; `stop()` joins producers and QFeeder before signaling the collector's final drain. SnapshotSrv and EmergencySender observe the shared flag by const reference and expose `run()`; do not add stop wrappers that mutate it. StreamSrv retains mutable flag access for failure propagation.
- Keep thread pinning unconditional and URLs in URLFactory. Do not add configurable message/archive byte limits, spool budgets or URL overrides without a new requirement. Retain protocol limits and explicit failures on ingress exhaustion or filesystem errors.
- Keep REST symbol uppercasing local to URLFactory. Preserve configured lowercase pairs, WebSocket names, timestamp provenance and units.
- Backblaze uses RAM ZIP uploads with emergency disk fallback only after exhausted retries. Delete spool files only after successful recovery. Do not add crash-time memory dumps, session/part suffixes, manifests or archive metadata logs. Preserve Python archive basenames and explicit same-second collision rejection.

### 11.3. Current implementation defaults

- The baseline described in MAP.md uses two preallocated byte rings (A/B, selected by CID) per configured market/stream, one producer per ring and one consumer. The physical storage layout, ring implementation, internal representation, caching, batching and ownership mechanics may be challenged under Sections 1–9. Preserve the hard contracts in Section 11.1, including required per-path publication, lifetime, FIFO and handoff behavior. In particular, do not introduce batching that changes required visibility or the `putNowait` contract.
- The baseline uses release/acquire publication and copies payloads before releasing ring space. Retain this unless an authorized optimization establishes an equivalent, valid C++ synchronization and lifetime argument and verifies it as required by Sections 5, 6 and 9. Required copying is not removable without an equivalent payload-lifetime contract.
- Keep controller polling simple and preserve the current pipeline and ownership in unrelated changes. Within an authorized optimization, equivalent internal changes are permitted; changes to the required lifecycle, routing, rotation, queue or persistence behavior require explicit authorization.
- TradeQueue `getMarket`, `empty`, `qsize`, `clear`, `close` and DepthQueue `market`, `empty`, `qsize`, `close` are normally defined in their `.cpp` files, with declarations in their headers. Inlining, header definitions and specialization are permitted when justified by the optimization objective and validated under Sections 1–9.

## 12. Configuration, deployment and secrets

- Main requires one JSON configuration path argument on Windows and Linux; wrong argument counts print usage and return 1. The shared application run configuration uses `bin/` and `winCfg.json`. CPU mappings come from JSON, not platform defaults. For the established c8ine.xlarge topology, downstream CPU 0 and receive CPU 1 are on different physical cores; CPUs 2/3 are their SMT siblings. Verify the actual target topology before using it as a benchmark assumption.
- Keep the case-sensitive JSON keys `sCfg` and `blobConnParamsEnv`. Required settings are `srbCapacityBytes`, `connTimeOutS`, `uploadRetryIntervalS`, `emergencyRetryIntervalS`, `downstreamCpu` and six named market/stream values in `ingress_cpu`. The legacy six-entry `ingressCpus` array remains readable. Zero-initialized storage is not an application default; programmatic callers must initialize these fields.
- Keep credential-file and process-environment parsing in BlobConnParams. Resolve credential paths against the JSON directory and preserve explicit JSON overrides, file values and environment fallback. Do not copy secrets into source, documentation or logs.
- Keep `DataSinkCfg::sourcePath` as absolute-path display metadata, not a JSON setting. Display null for an empty programmatic source path.
- Keep one production Intel toolchain and one application target with Debug/Release profiles. Preserve `/Qopt-streaming-stores:never` in the production configuration unless a change to that deployment requirement is explicitly authorized. Keep application and benchmark CLion configurations in Release, with Debug available for deliberate debugging and tests.
- Sections 2, 7 and 8 permit temporary isolated build and compiler-flag experiments. Comparative results from another compiler or target are diagnostic evidence, not proof of an improvement on the production Intel configuration. Do not introduce permanent build variants or change the deployment contract silently.

## 13. Naming, formatting and project conventions

- Types, classes, structs, enums, enum members and C++ filenames use `PascalCase`.
- Variables, fields, parameters, functions and methods use `camelCase`.
- Ported variable names must match Python 1:1 except for the conversion to camelCase/PascalCase. Do not introduce synonyms or new abbreviations: `stream_type` → `streamType`, `blob_conn_params` → `blobConnParams`, `usd_m_futures` → `usdMFutures`.
- Preserve source type names. Approved exceptions: `InstrumentsMatrix` → `InstrumentMatrix`, `SaveTarget` → `SaveTargetEnum`, `CmdReg` → `CmdRegEnum`.
- User-specified directory names, `main`, standard CMake names and `FLAGS_INTEL` are exceptions to the naming convention. Identifier casing changes must not alter transport codes, time units, protocol values or data formats.
- Write all code without comments: good code explains itself through clear names and structure. The only permitted comments are `TODO` notes identifying unfinished work. This rule also applies to build scripts and configuration code; keep explanations in project documentation instead. Document non-obvious invariants, synchronization arguments and assembly contracts outside the code.
- Use direct `std::cout` for console messages. Do not reintroduce a logger wrapper or continuity event files. Prefix WebSocket lifecycle console messages with the current UTC ISO 8601 timestamp including milliseconds, using `getUtcIsoTs` and direct `std::cout`.
- Startup compiler/version, optimization, assertion and Windows CRT information comes from compilation macros. Do not label these properties as a detected CMake Debug/Release profile or infer the profile from NDEBUG alone.
- Use the repository `.clang-format` for C++ formatting: four spaces per indentation level (no literal tabs), attached opening braces and a 120-character column limit. Signatures that fit stay on one line; multiline signatures use one parameter per line between separate opening and closing parenthesis lines. Use `BinPackParameters: OnePerLine` so short template argument lists such as `std::array<int, 6>` stay compact. Keep two empty lines between the final include and the remaining code; clang-format preserves existing spacing up to two empty lines but does not insert this separation automatically. Constructor initializer lists use a colon directly after the signature, then one initializer per line with four-space indentation; long initializers still wrap at 120 columns. Function braces remain attached. Access labels (`public:`, `private:`, `protected:`) are indented one level inside the class, with members one further level deeper (`IndentAccessModifiers: true`). Naming remains governed by the PascalCase/camelCase rules above; clang-format does not rename identifiers.
- Keep project documentation in English.

## 14. Repository-specific testing and documentation

- Keep regression tests and their support headers in `test/test/`, and `SrbConcurrentBenchmark.cpp`, `SrbSimpleBenchmark.cpp` and `ClientBenchmark.cpp` in `test/benchmark/`. Keep each hardcoded message in `test/benchmark/SrbConcurrentBenchmark.cpp` on one source line, exempt from the 120-character column limit.
- Keep the user-requested filename `test/test/srbManualTest.cpp`; its optional CMake target is `SrbManualTest` and its CLion run configuration is `srbManualTest` (Release).
- Queue regression test methods retain the exact Python `test_*` names, including existing typos. Preserve the adapted 17 TradeQueue and 26 DepthQueue cases, declaration/execution order, input strings, operations and assertions; do not normalize or repair the reference scenarios while porting. Other test identifiers use the normal casing rules. The removed pointer-identity tests and unrelated global-queue fixtures are approved exceptions to exact Python test preservation. Add necessary new correctness and performance checks without weakening the existing reference tests.
- Build and run relevant tests for code changes; check Debug and Release for CMake changes. For URLFactory changes, enable `BUILD_TESTING` and run its CTest entry in both profiles. Available targets and skipped integration tests are listed in MAP.md.
- Queue changes require checks for ordering, full/empty rings, wraparound, lost/duplicate records and shutdown with pending data. Do not add tests that merely repeat plain struct declarations.
- For documentation-only changes, check links, factual consistency and `git diff --check`; rebuilding is unnecessary.
- Update MAP.md only when module responsibilities or runtime contracts change. Update this file only when lasting working rules change. Edit existing sections instead of appending dated change logs or superseding instructions. Preserve reproducibility and useful failed experiments as required by Sections 8 and 9 using existing benchmark/evidence locations where appropriate, the task response or commit/PR description. Do not create replacement state/history documents.
- Report what verification actually establishes. A successful launch or isolated benchmark does not validate the full sink, live rotation or cloud persistence.

**Operating principle:** Search aggressively, preserve the declared semantics, and retain the best reproducibly validated implementation for the stated target and workload.

