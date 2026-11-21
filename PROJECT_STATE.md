# Project state

## WebSocket lifecycle timestamps - 2026-11-21

Added the existing getUtcIsoTs UTC millisecond prefix to Client Closing and StreamService rotation-start and successful-switch messages, matching Starting. Direct std::cout output remains in place. Preserved the user's DepthQueue edits and left Python untouched.

Validation: Intel Debug and Release application builds passed; both executables returned usage on launch without configuration. Reviewed all four lifecycle messages for the shared timestamp prefix. No live connections or rotation were exercised. Evidence: build/WsTimestampCheck.log.

## TradeQueue unused pair count removal - 2026-11-19

Removed the unused TradeQueue pairsAmount field and pairsN constructor argument. Its explicit constructor now accepts only market. Updated QueuePool and all 21 test constructor calls without changing the 17 test cases, their order, fixtures or assertions. The no-op updatePairsN compatibility method remains; DepthQueue still uses its pair count. Preserved existing user changes and left Python untouched. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md.

Validation: Intel Debug and Release application and TradeQueueTest builds passed; each complete TradeQueue suite passed 17 tests with zero failures. Formatting checks passed for the changed TradeQueue declaration/definition and the full QueuePool and TradeQueueTest files; git diff --check passed. Evidence: build/TradeQueuePairsCheck.log. No live sink was started.

## DepthQueue method definitions - 2026-11-19

Moved market, empty, qsize and close definitions to DepthQueue.cpp and retained declarations in DepthQueue.hpp, including nodiscard attributes. Signatures, behavior and mutex protection are unchanged. No explicit inline specifiers were added to out-of-line definitions. Updated MAP.md and AGENTS.md; preserved earlier changes and left Python untouched.

Validation: Intel Debug and Release application and DepthQueueTest builds passed. Both complete DepthQueue suites passed 26 tests with zero failures. clang-format and git diff --check passed. Evidence: build/DepthQueueMethodsCheck.log. No live sink was started.

## DepthQueue unused transport removal - 2026-11-19

Removed the unused DepthQueue srb field, globalQueue constructor argument and queue include. Removed its pointer-identity test and adapted three local-queue cases while preserving message fixtures, filtering assertions, remaining test names and relative order. Updated MAP.md, IMPLEMENTATION.md and the explicit test-compatibility exception in AGENTS.md. Python and earlier user changes remain untouched.

Validation: Intel Debug and Release application and DepthQueueTest builds passed. Each complete DepthQueue suite passed 26 tests, including the original comparison benchmark, with zero failures. clang-format and git diff --check passed. Evidence: build/DepthQueueCheck.log. No live sink was started.

## TradeQueue method definitions - 2026-11-19

Moved getMarket, empty, qsize, clear and close definitions to TradeQueue.cpp, retaining declarations in TradeQueue.hpp. Signatures, locks and behavior are unchanged. No explicit inline specifiers were added to out-of-line definitions. Existing user changes and Python sources were preserved. Updated MAP.md and AGENTS.md.

Validation: Intel Debug and Release application and TradeQueueTest builds passed; both complete TradeQueue suites passed 17 tests with zero failures. clang-format and git diff --check passed. Evidence: build/TradeQueueMethodsCheck.log. No live sink was started.

## TradeQueue unused transport removal - 2026-11-19

Removed only TradeQueue srb, the globalQueue constructor argument and the queue include. Preserved the user's market/getMarket rename and left DepthQueue unchanged. Removed the pointer-identity test and adapted three local-queue cases without changing message fixtures or filtering assertions; all 17 remaining cases retain their names and relative order. Updated the explicit Python-compatibility exception in AGENTS.md, MAP.md and IMPLEMENTATION.md. Python remains unchanged.

Validation: Intel Debug and Release application and TradeQueueTest builds passed; each full TradeQueueTest suite passed 17 cases with zero failures. clang-format and git diff --check passed. Evidence: build/TradeQueueCheck.log. The initial build lacked the Windows SDK environment; the successful rerun used vcvars64. No live sink was started.

## Compiler and compilation details - 2026-11-19

Added direct startup output in Main.cpp for the Intel compiler version, optimization and assertion status, plus CRT mode on Windows, using compiler/preprocessor macros. No functions, classes, structs, dependencies or CMake definitions were added. The output reports compilation properties rather than guessing a Debug/Release profile. Read the Python facade reference without modifying it.

Validation: Intel Debug and Release builds and all 25 selected offline CTest entries per profile passed (benchmarks excluded). Running each application with a verified missing configuration path printed Intel oneAPI 2025.3.1; Debug reported unoptimized/assertions enabled/debug CRT, and Release reported optimized/assertions disabled/release CRT. Both stopped at configuration loading with exit code 1; missing-argument usage behavior also passed. No workers or network requests were started. clang-format and git diff --check passed. Build/CTest evidence: build/CompiledConfigCheck.log. Linux was not built or run.

## Configuration source path - 2026-11-19

Added one sourcePath string to DataSinkCfg. fromFile records and opens the absolute path and uses its parent directory for relative credential-file paths. prettyPrint displays the escaped sourcePath first, or null when empty for programmatic configurations. No JSON setting, helper or dependency was added. Read the Python configuration reference without modifying it; updated MAP.md and AGENTS.md.

Validation: Intel Debug and Release builds and all 25 selected offline CTest entries per profile passed (benchmarks excluded). The existing loader/credential-file harness passed in both profiles after supplying explicit time values in its outdated local fixture. Relative and absolute configuration paths containing spaces produced identical output with the expected escaped absolute sourcePath in both profiles. clang-format and git diff --check passed. Build and harness evidence: build/CompiledConfigCheck.log and the latest successful build/ScfgCheck.log entries. No application workers or network requests were started; Linux was not built or run.

## DataSinkCfg simplification - 2026-11-19

Simplified `validate` and `fromFile` without adding types, helpers or dependencies. Validation caches the active markets and replaces two character-processing lambdas with one direct loop. The loader removes temporary elements used only to inspect field presence, the save-target search flag/loop, unnecessary string construction and the optional wrapper around required ingress CPUs. `fromFile` shrank from 134 to 124 lines. Corrected omitted `streamTypes` handling to retain both default streams, as required by the existing configuration contract. Preserved concurrent `prettyPrint` edits and the preceding BlobConnParams extraction; the Python reference was read without modification.

Validation: final Intel Debug and Release builds passed, with all 25 selected offline CTest entries per profile (benchmarks excluded). The existing loader/credential-file harness passed in both profiles, plus 63 configuration cases per profile covering normalization, duplicates, stream defaults/selections, targets, missing/removed fields, integer boundaries, capacity, CPU arrays, wrong JSON types and time limits. An intermediate concurrent save restored older method bodies; changes were reapplied before the final builds and checks. Evidence: build/CompiledConfigCheck.log, the latest build/ScfgCheck.log entries and build/ConfigSimplificationCheck.log. clang-format and git diff --check passed. No application workers or network requests were started; Linux was not built or run.

## Configuration display simplification - 2026-11-19

Shortened DataSinkCfg::prettyPrint by passing the existing market objects directly to its lambda, borrowing streamTypes instead of copying, combining pair separators and scalar output, and replacing the CPU index loop with standard std::format array formatting. No new structs, classes, helpers or dependencies were added. The printed format, fields, escaping and omission of blob parameters are unchanged. Preserved prior changes and read the Python DataSinkCfg without modifying it.

Validation: Intel Debug and Release builds and all 25 selected offline CTest entries per profile passed (benchmarks excluded). The existing configuration harness passed in both profiles. Two captured pre-change outputs matched byte for byte after rebuilding in each profile, covering multiple/empty markets, different stream selections, boolean values, CPU IDs and escaped path characters. clang-format and git diff --check passed. Evidence: build/CompiledConfigCheck.log, the latest build/ScfgCheck.log entries and build/PrettyPrintCheck.log. No live sink/cloud requests were started; Linux was not built or run.

## BlobConnParams parser simplification - 2026-11-19

Replaced the temporary key/pointer pair loop with four direct field assignments, removed its utility include, replaced character-by-character inline-comment scanning with string searches, used starts_with for quote detection and flattened the environment loader guard. No new types, helpers, dependencies or public API were added. Existing BOM/export/quote/comment handling, malformed-line rejection, unknown-key handling and value precedence remain intact. Preserved the preceding extraction and read the Python BlobConnParams without modifying it.

Validation: Intel Debug and Release builds and all 25 selected offline CTest entries per profile passed (benchmarks excluded). The existing configuration harness passed in both profiles. Additional dummy-file checks passed 11 valid syntax cases, six malformed cases and explicit-empty precedence per profile. clang-format and git diff --check passed. Evidence: build/CompiledConfigCheck.log, the latest build/ScfgCheck.log entries and build/BlobEnvSyntaxCheck.log. No live sink/cloud requests were started; Linux was not built or run.

## BlobConnParams loading ownership - 2026-11-19

Moved the existing credential-file parser from DataSinkCfg.cpp into BlobConnParams::loadEnvFile in enums/BlobConnParams.cpp, alongside the existing loadEnvironment implementation. The header keeps declarations and the same four optional fields. DataSinkCfg retains JSON parsing, relative path resolution and override ordering. No new structs, classes, dependencies or loader layers were added; parsing and error behavior are unchanged. Registered the source in the application and legacy RuntimeTest CMake targets. Updated MAP.md and AGENTS.md; read the Python configuration types without modifying them.

Validation: Intel Debug and Release builds passed, with all 25 selected offline CTest entries per profile (benchmarks excluded). The existing loader-only harness passed in both profiles, including relative/absolute credential-file paths, dummy credential values, secret omission from output, missing/malformed files and configuration validation. clang-format and git diff --check passed. Evidence: build/CompiledConfigCheck.log and the latest run appended to build/ScfgCheck.log. No live sink or cloud requests were started; Linux was not built or run.

## Timeout JSON names and explicit settings - 2026-11-19

Fixed the reported Invalid runtime memory or timeout limits startup failure. The user's JSON supplied connTimeOutS/uploadRetryIntervalS/emergencyRetryIntervalS while the loader still read connectTimeoutSeconds/retryDelaySeconds/retryIntervalSeconds. With the user's removed defaults, the sink's value-initialized timeout fields remained zero and failed validation. Loader and prettyPrint now use the supplied C++-matching names. Required-field checks cover memory capacity, all three timeout/retry settings and CPU assignments. Validation identifies individual invalid fields. Added zero initialization for the four scalar members to prevent indeterminate values in direct callers, without restoring application defaults. ClientBenchmark explicitly supplies its previous values. Preserved the user's Windows/Linux JSON contents and unrelated edits, including the current Linux CPU mapping. Updated configuration contracts and read Python DataSinkCfg without modifying it.

Validation: Intel Debug and Release builds passed, with all 25 selected offline CTest entries and ClientBenchmark per profile. The loader-only harness verified nondefault timeouts, missing required fields, zero positive-only timeouts, invalid capacity, CPU validation, both current platform JSON copies with credentials disabled/local output, and dummy credential-file cases. No live sink or Backblaze requests were started; ClientBenchmark uses loopback. Evidence: build/CompiledConfigCheck.log, build/ScfgCheck.log and build/TimeoutConfigBenchmark.log. clang-format and git diff --check passed. Linux native runtime and real cloud permissions remain unverified.

## CPU assignments in platform JSON files - 2026-11-19

Removed the Windows CPU mapping from sCfg member initializers. CPU fields remain zero-initialized for memory safety; the JSON loader now requires sCfg.downstreamCpu and sCfg.ingressCpus explicitly. Preserved the user's separate bin/LinuxCfg.json and bin/winCfg.json files, corrected their still-lowercase scfg keys to sCfg, and added Linux downstream CPU 0 with six receive CPU 1 entries and Windows downstream CPU 10 with receive CPUs 14/0/12/6/2/4. Main selects the file through its existing path argument; no automatic platform-selection code was added. CLion now passes winCfg.json. ClientBenchmark explicitly sets its prior mapping so removing struct defaults does not change benchmark affinity. Other settings, including the existing credential-file paths, were preserved. Read Python DataSinkCfg without modifying it; updated README.md, MAP.md, IMPLEMENTATION.md and AGENTS.md.

Validation: Intel Debug and Release builds passed, with all 25 selected offline CTest entries plus ClientBenchmark in each profile. The loader-only harness loaded both platform JSON copies with local output and credentials disabled, verified their exact CPU mappings, rejected missing CPU keys, and retained its settings/credential-file validation checks. No application workers or external services were started; ClientBenchmark uses loopback. Evidence: build/CompiledConfigCheck.log, build/ScfgCheck.log and build/CpuConfigBenchmark.log. clang-format and git diff --check passed. Linux native compilation, affinity and runtime remain unverified; LinuxCfg.json still contains the user's Windows credential-file path and must be adjusted for deployment or use environment-only credentials.

## Final configuration key spelling - 2026-11-19

Changed the loader from scfg to sCfg and from envFile to blobConnParamsEnv, including the local path variable, errors, printed settings label and current documentation/rules. The user's saved prodCfg.json already used blobConnParamsEnv but still contained scfg; changed only that key to the requested sCfg. Preserved all other configuration and working-tree edits. Prior key spellings are no longer read. Credentials-file parsing, relative path resolution, precedence and environment fallback are unchanged. Read Python DataSinkCfg without modifying it.

Validation: Intel Debug and Release builds and all 25 selected offline CTest entries per profile passed. The updated loader-only harness verified nondefault sCfg fields, CPU/capacity rejection, blobConnParamsEnv absolute and relative paths containing spaces, all four dummy credential values, credential omission from prettyPrint, and missing/malformed credentials-file errors in both profiles. No real credentials were read and no workers or network requests were started. Evidence: build/CompiledConfigCheck.log and build/ScfgCheck.log. clang-format and git diff --check passed. Linux was not built or run.

## JSON scfg settings - 2026-11-19

Updated DataSinkCfg::fromFile to read the user's renamed scfg section instead of runtime. Previously the new section was ignored, leaving defaults that happened to match the current savePath/showLogo/snapshots values. Updated the local parser variable, obsolete-setting error label, prettyPrint section label and current configuration documentation. C++ retains cfg.sCfg. The former runtime JSON key is no longer read; missing scfg fields retain defaults. Preserved the user's prodCfg.json and all prior edits. Read Python DataSinkCfg without changing the Python project.

Validation: Intel Debug and Release builds and all 25 selected offline CTest entries per profile passed. A local loader-only harness linked production objects and verified all 11 scfg fields using nondefault fixture values, the prettyPrint label, invalid CPU-array rejection and invalid ring-capacity rejection in both profiles. The harness started no workers or network requests and used no credentials. Evidence: build/ScfgCheck.cpp, build/ScfgCheck.ps1 and build/ScfgCheck.log. clang-format and git diff --check passed. Linux was not built or run; legacy runtime/integration targets remain skipped.

## Configuration path argument - 2026-11-19

Main.cpp now requires exactly one JSON path argument and passes argv[1] to DataSinkCfg::fromFile. Missing or extra arguments print usage and return 1. The shared CLion Release configuration passes prodCfg.json from bin/. Preserved the user's JSON rename/content, 100-ms wait, signal handlers and concurrent TODO note. Updated startup documentation and AGENTS.md. Read Python DataSinkCfg without modifying the Python project; no loader or CMake changes were needed.

Validation: final Intel Debug and Release builds passed, with all 25 selected offline CTest entries per profile (benchmarks excluded). Both executables passed checks for missing/extra arguments, missing files and absolute/relative paths containing spaces. The supplied JSON fixture reached the expected empty-instruments validation error before worker startup. CLion XML, clang-format and git diff --check passed. Log: build/CliConfigCheck.log. Linux was not built or run.

During the initial check, a concurrent Main.cpp save restored the hardcoded production path before compilation. The no-argument check therefore started the sink; that assistant-launched process was forcibly stopped after discovery. Its live activity and remote writes were not verified. The argument change was reapplied while preserving the new TODO, then rebuilt and rechecked as described above; final CLI checks did not start workers.

## Snapshot REST casing and Windows readiness - 2026-11-19

Fixed URLFactory::getDifferenceDepthSnapshotUrl to uppercase a local copy of the symbol for every market. DataSinkCfg validation lowercases pairs; sending those unchanged caused Spot REST HTTP 400. Live comparison confirmed lowercase Spot rejection and uppercase success; USD-M accepted both forms. Added regression assertions for lowercase/mixed-case Spot and lowercase USD-M/COIN-M symbols, including unchanged AssetParams. Read the Python URL factory and snapshot service without modifying them. Preserved the user's Main.cpp/JSON edits and concurrent test-directory reorganization; the regression now lives in test/test/URLFactoryTest.cpp. Updated MAP.md, IMPLEMENTATION.md and the lasting REST casing/current Windows startup rules in AGENTS.md.

Validation: final Intel Debug and Release application builds passed, with all 25 selected offline CTest entries per profile (benchmarks excluded). Both caches retain BUILD_TESTING=ON and their intended profiles. Changed C++ passes repository clang-format; git diff --check passes. Log: build/SnapshotBuild.log.

The local build/SnapshotCheck.cpp harness links production application objects with compiler-only private access. A separately compiled copy of Network.cpp renames only httpRequest so the harness can redirect fixture GETs while retaining actual curl HTTP, TLS, cancellation, parsing, writing, compression and S3 signing; live modes keep the original Binance URLs. No production test hooks, URL overrides, dependencies or CMake targets were added. build/SnapshotCheck.py independently verifies ZIP CRC/contents, Python filenames, millisecond _rq/_rc, exact price/quantity strings and AWS SigV4 with dummy credentials. Debug and Release each passed JSON/ZIP/cloud output; retries succeeding without spool; five-attempt exhaustion with byte-identical spool output; failed recovery retaining files; successful recovery deleting them; HTTP 429, malformed JSON and missing lastUpdateId; disabled/pre-cancelled operation; periodic run/shutdown; cancellation during a delayed HTTP response; and explicit filesystem failure propagation. Trade-only COIN-M was excluded from every snapshot cycle.

Release live checks downloaded BTCUSDT/ETHUSDT snapshots from Spot (5,000 levels per side) and USD-M (1,000 levels per side), validated actual local ZIPs, then verified live snapshots uploaded through the production S3 client to a signed local fixture. An additional bounded run of the actual facade with the current instruments and CPU settings, shortened test intervals and a local S3 destination saved four snapshots and 36 stream archives covering all nine configured instrument/stream keys, then completed shutdown/final draining. The actual application JSON loads successfully, credentials are present, the Backblaze endpoint format is accepted, and all configured Windows CPU affinities work. The shared application run configuration remains Release from bin/; runtime.snapshots is already true with a 180-second interval.

Evidence: build/SnapshotCheckBuild.log, build/SnapshotCheck.log, build/SnapshotCheckBuild.ps1/.cmd and build/SnapshotCheck-l4h6u_q8/. Readiness scope: the snapshot code and current Windows runtime passed these checks. No request or test object was sent to the real Backblaze bucket; actual credential permissions and remote commitment there remain unverified. Legacy runtime/integration CMake targets remain skipped. No Linux validation or long-duration production run is claimed.

## Test and benchmark directories - 2026-11-19

Moved SrbBenchmark.cpp and ClientBenchmark.cpp into test/benchmark/ and the remaining six test/support files into test/test/. Updated CMake source paths, test includes, MAP.md and AGENTS.md. Executable names, CTest registrations and shared CLion Release configurations are unchanged. Preserved all existing user changes, including URLFactoryTest.cpp additions. This is a directory reorganization with no Python port or Python project changes.

Validation: Intel Debug and Release builds passed, along with all 27 available CTest entries per profile, including both complete benchmarks. Hash comparisons confirmed that all eight moved files retain their original contents except for the required include-path changes. git diff --check passed. Log: build/TestLayoutCheck.log. Legacy runtime/integration targets remain skipped; no live Binance or cloud service was started.

## Nested market configuration - 2026-11-18

Grouped pairs and streamTypes inside each C++ InstrumentMatrix market using MarketInstruments and updated Main.cpp to the requested nested layout. Removed the separate streamTypes map. Existing getters continue to serve pool/service callers; the loader replaces default streams for explicit JSON selections and retains both streams for legacy pair arrays. Preserved concurrent user edits selecting only USD-M BTCUSDT Trade and Linux cliCpus {1, 2, 1, 2, 1, 2}; the active USD-M Trade receiver therefore uses CPU 2. Intervals and output remain unchanged. Removed an accidental trailing `ok` after ds.run() that prevented compilation. Read the Python InstrumentMatrix without modifying it. Updated configuration documentation and the lasting nesting rule; preserved other pre-existing changes.

Validation: Intel Debug and Release builds and all 25 selected offline CTest entries per profile passed. A local harness linked against production objects passed nine loader/pool scenarios in each profile: Trade-only Spot, Depth-only USD-M, Trade-only COIN-M, legacy arrays, empty streams, empty pairs, duplicate streams, the five-stream application selection and invalid-stream rejection. Logs: build/NestedInstrumentsCheck.log and build/NestedConfigBehavior.log; harness: build/NestedConfigCheck.cpp. Edited Main.cpp/InstrumentMatrix.hpp pass clang-format and git diff --check passes. No live services were started; Linux remains unverified.

## Hardcoded application configuration for the VM - 2026-11-17

Replaced Main.cpp's absolute Windows JSON path with a direct DataSinkCfg initializer, preserving the current example's instruments, stream selections, Backblaze target, 60-second collection, 180-second snapshot interval, 1800-second connection lifetime, disabled snapshots and ../dump/ output. Made existing memory/timeouts and Windows affinity explicit. Linux selects downstream CPU 0 and receive CPU 1 for all configured streams, matching the supplied c8ine.xlarge topology. Backblaze parameters are populated by existing validation from the process environment; main no longer loads an env file. Updated MAP.md, IMPLEMENTATION.md, README.md and AGENTS.md. Read the Python entry point and configuration type without modification; preserved the pre-existing untracked scripts/ directory.

Validation: Intel Debug and Release application builds passed, along with all 25 selected offline CTest entries per profile (ClientBenchmark and srbBenchmark excluded). Log: build/VmMainConfigCheck.log. Main.cpp passes repository clang-format and git diff --check passes. No sink process, Binance connection or cloud upload was started. Linux compilation, affinity and live collection remain unverified until testing on the VM.

## Manual SRB entry point - 2026-11-14

Added the user-requested test/srbManualTest.cpp with its own main, five hardcoded synthetic BTCUSDT combined-stream trade messages and five explicit putNowait(msg, ts, cid) calls. The example uses a 4-KiB SRB, fixed synthetic epoch-nanosecond receive timestamps and CID false. Trade E/T values are epoch microseconds. It closes the producer, drains pending messages with getNowait, prints their JSON and metadata in FIFO order, and checks the final count and empty state. It requires no network or sink configuration. Added the optional SrbManualTest target, srbManualTest CTest entry and shared Release CLion run configuration with build-before-run. Documented the requested filename exception in AGENTS.md and the entry point in MAP.md. Existing user configuration changes were preserved; Python was read without modification.

Validation: Intel Debug and Release target builds and srbManualTest CTest passed in both profiles, reading all five messages and ending with an empty SRB. Log: build/SrbManualCheck.log. This is an offline manual API example, not a performance or live-sink test.

## Busy-polling receive timestamps - 2026-11-14

Kept the user's already-active Client busy-poll loop and removed its commented-out idle sleep. WebSocket now samples epochNs only after a successful nonempty curl_easy_recv, before appending input, parsing frames or locking the SRB producer. CURLE_AGAIN, transport failures and empty reads no longer call the clock. Messages completed by one read retain its shared timestamp. No new production fields, classes, structs, configuration or dependencies were added. Preserved other user edits, including StreamService and Client layout changes; read the Python client without modification. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md.

Validation: Intel Debug and Release builds passed, with all 24 selected URL/queue CTest entries per profile. Full ClientBenchmark passed in both profiles: 100,000 warmup records and three runs of 10,000,000 records, verifying payload/order/timestamp/CID/count and final emptiness. The existing local TLS fixture relinked against the updated Release objects received all 10,000 synthetic messages through Client/SRB. First-to-last receive timestamp span was 0.964 ms; this is a local burst observation, not a controlled performance comparison or proof of resolving the historical 5.8-second Binance lag. The changed WebSocket range passes clang-format and git diff --check passes. Logs: build/ReceivePollingCheck.log, build/ReceivePollingClientDebug.log, build/ReceivePollingClientRelease.log and build/ReceivePollingTls.log. No live Binance/cloud connection was started for this change.

## UTC timestamp helper - 2026-11-14

Extracted startup timestamp formatting into the single inline getUtcIsoTimestamp() function in utils/TimeUtils.hpp. Client calls it directly, preserving the user's timestamp-first output order and UTC millisecond format. No classes, structs, fields or build configuration were added. Read Python utils/time_utils.py without modification and updated MAP.md.

Validation: Debug build passed; Release Client.cpp compilation and ClientBenchmark linking passed. All 24 selected URL/queue CTest entries passed per profile. Release application linking was blocked by the running Release executable (LNK1104); the running process was left untouched. Edited code passes clang-format and git diff --check passes. Logs: build/TimeUtilsCheck.log and build/TimeUtilsVerify.log. No live client was started for verification.

## Client startup UTC timestamp - 2026-11-14

Added current UTC time with millisecond precision (YYYY-MM-DDTHH:MM:SS.sssZ) to the existing Client Starting output using std::format and system_clock floored to milliseconds. Preserved the user's CPU output and other working-tree changes. No fields or helpers were added. Read the current Python core/client.py without modification and updated MAP.md.

Validation: Intel Debug and Release builds and all 24 selected URL/queue CTest entries per profile passed. The edited Client.cpp range passes clang-format and git diff --check passes. Log: build/ClientStartTimestampCheck.log. No live client was started.

## Stream controller sleep interval - 2026-11-14

Changed the existing streamLoop sleep to 100 ms without newCli and 1 ms while newCli exists, using a single conditional expression. No fields, classes, structs, configuration or additional checks were added. Client receiving remains on its own thread; normal-operation failure, shutdown and rotation detection may wait for the remaining 100-ms sleep plus scheduler delay. Read the Python stream_service.py without modification and preserved the user's InstrumentMatrix.hpp changes. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md.

Validation: Intel Debug and Release builds passed, along with all 24 selected URL/queue CTest entries per profile. StreamSrv.cpp passes clang-format and git diff --check passes. Log: build/StreamLoopSleepCheck.log. No live connection/rotation test or CPU measurement was performed; these checks do not quantify CPU savings or controller response latency.

## Unlimited WebSocket overlap - 2026-11-08

Removed sCfg.wsOverlapS and the runtime.overlapTimeoutSeconds loader/printed setting. StreamService now uses its deadline only to start a rotation and waits without an overlap timeout for queue.didWsSwitch. Shutdown, client failures, ingress exhaustion and serialized overlap ownership retain their existing handling. Configuration retains the connection-setup allowance before the existing 24-hour boundary, without reserving a fixed overlap duration. Unknown JSON keys remain ignored. Preserved the existing srbMutex rename and read the Python reference without modification. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md.

Validation: Intel Debug and Release builds passed, along with all 24 selected URL/queue CTest entries per profile. Benchmarks were excluded; no live Binance/cloud service or prolonged WebSocket overlap was run. Log: build/UnlimitedOverlapCheck.log. Changed C++ files pass clang-format, git diff --check passes, and application/configuration/test sources contain no remaining overlap timeout references.

## Project build and run profile audit - 2026-11-08

Audited all shared run configurations, local CLion test selections, both compiler caches, generated compilation commands, CMake File API configurations, executable link options and dependency libraries. UnhumanBinanceDataProcessor.run.xml still selected Debug; changed it to Release and set its working directory to bin/ as documented. Both dedicated benchmark configurations already selected Release. No C++ code or compiler optimization settings were changed by this audit. A concurrent user rename from mutex to srbMutex in StreamSrv.cpp was preserved.

Both native build trees use Intel 2025.3 icx-cl.exe, Ninja and BUILD_TESTING=ON. Release application/test sources have /O3 /QxHost, /MD and no /Od, /RTC1 or debug linking; dependency libraries have /O2 and /MD. Debug consistently uses /Od, /RTC1 and /MDd. Local All CTest and individual queue test configurations intentionally select Debug, so benchmarks run through All CTest are Debug runs. Plain CMake without a selected build type also retains the documented Debug default. Existing legacy runtime/integration targets remain unavailable; no attempt was made to restore that removed pipeline.

Validation: checked all 505 generated compile commands per profile, the six project executable link settings, all three shared run configurations and their build-before-run actions. Replayed the CLion configure arguments, built both profiles and ran all 26 available CTest entries per profile, including the complete ClientBenchmark. Repeated the configuration audit afterward: build types, target availability, compiler paths and flags remained correct. The application itself was not launched, avoiding live Binance/cloud activity. Logs and the local audit script are build/BuildConfigurationAudit*. git diff --check passed. Updated MAP.md, README.md and the lasting run-profile rule in AGENTS.md.

## Standalone ClientBenchmark configuration - 2026-11-08

The CLion ClientBenchmark configuration referenced RuntimeTest, which is skipped while ArchiveSegmentStore.cpp is absent. Added a standalone optional ClientBenchmark target before that skip, using the existing benchmark and production Client/SRB/WebSocket/network sources. The benchmark now has main() with failure reporting; its workload, timing and verification are unchanged. The Release run configuration targets ClientBenchmark directly without arguments, and CTest retains its 600-second serial entry. No application behavior, new classes or dependencies were introduced.

Also replaced bare icx-cl compiler overrides in the shared CLion profiles with matching absolute Intel 2025.3 icx-cl.exe FILEPATH values. A CLion reload had reset compiler caches, switched Release to Debug and disabled BUILD_TESTING, making test targets disappear again. Final repeated configuration using the CLion compiler arguments preserves both profile types and BUILD_TESTING=ON without compiler-reset messages. Updated MAP.md, IMPLEMENTATION.md and the optional executable list in AGENTS.md.

Validation: Intel Debug and Release application/test builds and all 26 CTest entries per profile passed. The full ClientBenchmark verified 100,000 warmup records and three runs of 10,000,000 records in each profile, including payload/order/timestamp/CID/count and final emptiness. These are local loopback tests, not Binance or cloud tests. The initial profile-labelled runs were repeated after detecting the cache reset; final evidence is build/ClientBenchmarkProfiles.log for Release and build/ClientBenchmarkDebug.log for Debug. Reload evidence is build/ClientBenchmarkReload.log. XML target/profile/argument checks, clang-format and git diff --check passed. Legacy runtime/integration targets remain skipped.

## Restore CLion Ninja builds - 2026-11-08

Both native CLion build directories lacked build.ninja after incomplete configuration. The Release cache had reached the zlib download, and a direct github.com archive request timed out without receiving data. Switched the three dependency URLs to GitHub's direct codeload.github.com archive endpoints; versions and SHA-256 pins are unchanged. Reconfigured the existing Debug and Release directories with Intel oneAPI and BUILD_TESTING=ON, preserving application source edits and CLion profiles.

Validation: both application builds and all 25 available CTest entries per profile passed. Final caches explicitly contain Debug/Release respectively and BUILD_TESTING=ON; build.ninja exists in both directories. The Release build command now succeeds. Logs: build/RestoreReleaseDirect.log, build/RestoreDebug.log and build/RestoreVerified.log. Full runtime/integration targets remain skipped because ArchiveSegmentStore.cpp is absent. No sink or live network data service was run.

## Configured market and stream allocation - 2026-11-08

Added per-market JSON objects with pairs and streamTypes (Depth/Trade). Omitted markets and empty lists create no queue, SRB or client. Legacy pair arrays and C++ configurations without stream selections retain both streams. QueuePool and SrbPool each now contain one owning map, replacing six unconditional members and borrowed lookup tables. Objects are constructed in place only for configured entries; duplicate selections create no duplicate instances or controllers. StreamService starts from queueLookup, QueueFeeder no longer checks zero-pair queues, and DataCollector visits concrete variants by reference. Shutdown closes only existing rings. No new classes, structs, dependencies or targets were added, and the Python reference was read without modification.

SnapshotSrv and its facade thread are constructed only when snapshots are enabled and a Depth stream exists. Snapshot requests skip markets without Depth. EmergencySender remains Backblaze-only. Updated the example, README.md, MAP.md, IMPLEMENTATION.md and AGENTS.md. At the default ring capacity, Spot/Trade allocates 16 MiB of ring storage, one market with both streams allocates 32 MiB, and the supplied five-stream example allocates 80 MiB instead of 96 MiB. These figures exclude queue and other application memory.

Validation: Intel C++26 Debug and Release builds passed. All 25 available CTest entries and the complete 18-trade/27-depth suites passed in both profiles. The offline build/ConfiguredPoolsCheck.cpp harness passed all 63 nonempty stream selections per profile: exact queue/SRB counts, registry cleanup, missing lookups, bounded feeder backlog, CID rejection, FIFO/timestamp conversion, exact JSON final-drain records, legacy arrays, empty lists, duplicate selections, invalid configurations and 10,000 concurrent records through repeated ring wraparound. build/ConfiguredPoolsLifecycle.cpp additionally passed 12 single-stream facade cases per profile, checking snapshot instance/thread selection, absent JSON emergency workers, producer completion and cleanup. The lifecycle harness uses compiler-only private access without changing production APIs. Logs/scripts are build/ConfiguredPools*. Changed C++ files pass clang-format and git diff --check passes. Runtime/integration CMake targets remain skipped because ArchiveSegmentStore.cpp is absent; no Binance, snapshot HTTP or cloud request was made. No performance measurement is claimed.

## Client receive threads with downstream controllers - 2026-11-07

StreamService retains its facade thread and up to six streamLoop controller threads, now all pinned to cfg.sCfg.downstreamCpu. Each Client owns a std::jthread for connection setup and receiving on its configured cliCpus entry. Old/new clients share that CPU; overlapLock still permits only one AssetParams to rotate at a time. Controllers inspect failures, deadlines and didWsSwitch with a 1-ms pause, without socket polling. Moved the service thread vector from a member into run(). No new class, struct, ring or transport layer was added.

Each streamLoop owns one mutex shared by its clients, held only around putNowait in the receive callback. This serializes the existing SRB producer endpoint despite client-thread preemption; the SRB and Client::putNowait implementations remain unchanged. Switching mode is installed before the candidate thread starts. Client open state is atomic, errors use FailureState, and close joins before socket cleanup. Controllers join both clients before publishing producer completion, then check worker errors again to retain late shutdown failures. CPU-affinity errors now use std::invalid_argument to preserve fatal setup behavior across worker error propagation. Qualified the existing sCfg constructor type to resolve its member-name hiding without renaming it. The corresponding current Python stream_service.py, stream_listener.py and facade were read without modification.

Validation: Intel C++26 Debug and Release application builds passed. Local WebSocket harnesses measured actual OS thread affinity: one service thread plus six controllers on downstream CPU 0, six clients on their six configured CPUs, and exactly one extra client on its old client's CPU during overlap. Both profiles passed 20,200 exact records through a shared ring with per-CID FIFO, wraparound and final draining; repeated successful trade/depth rotations; same-CID reconnect; shutdown during pending overlap; overlap timeout/failure; fatal ring exhaustion; and invalid-affinity propagation. All 25 available CTest entries and the complete 18-trade/27-depth suites passed per profile. The updated ClientBenchmark compiled in both profiles; a reduced offline copy verified a 1,000-message warmup and three 10,000-message runs per profile, without claiming performance results. The full 10-million-message benchmark was not run. Harnesses and logs are build/ClientControl*. Changed client/service/benchmark files pass clang-format; git diff --check passes. Full runtime/integration targets remain skipped because ArchiveSegmentStore.cpp is absent. No live Binance or cloud service was called.

## Save path and logo moved into RuntimeCfg - 2026-11-07

Moved savePath and showLogo from DataSinkCfg into RuntimeCfg, preserving defaults ../dump/ and true. Updated collector, snapshot, emergency recovery and facade uses, configuration validation/printing, JSON loading, the example and test fixtures. JSON now reads runtime.savePath and runtime.showLogo only. Updated README.md, MAP.md and IMPLEMENTATION.md. Existing timeout names and values were preserved; the Python reference was read without modification.

Validation: Intel C++26 Debug and Release builds and all 25 available CTest entries per profile passed. An extracted copy of the existing configuration/environment regression passed in both profiles, including nested path/logo loading and creation of the selected output directory. The existing DataCollectorCheck harness passed periodic/final JSON and ZIP output, concurrent production and writer-failure cases in both profiles using runtimeCfg.savePath. Modified Python fixtures and example JSON parse successfully; changed C++ passes clang-format and git diff --check passes. Logs/harnesses are build/RuntimePath*. Full runtime/integration targets remain skipped because ArchiveSegmentStore.cpp is absent. No live services were called.

## Unused archive record limit removed - 2026-11-07

Removed archiveSegmentRecords from RuntimeCfg, JSON loading, validation and configuration printing. Removed obsolete fixture settings and the historical collision scenario that depended on record-count rotation. The periodic collector still writes on fileDurationSeconds and shutdown; same-second filename protection remains. Updated MAP.md and IMPLEMENTATION.md. Preserved the user's runtime timeout renames and values; Python reference configuration was read without modification.

Validation: Intel C++26 Debug and Release builds passed, including the current timeout field names. All 25 available CTest entries passed in each profile. Modified Python fixtures parse successfully, modified C++ passes clang-format, git diff --check passes, and no archiveSegmentRecords references remain in application or test sources. Full runtime/integration targets remain unavailable because ArchiveSegmentStore.cpp is absent.

## Runtime configuration simplification - 2026-11-07

Removed maxMsgBytes (JSON maxMessageBytes), archiveSegmentBytes, maxSpoolBytes, pinThreads, streamUrls, snapshotUrls and spoolBudget from RuntimeCfg, loading and printing. Removed SpoolBudget and its writer/recovery reservations. EmergencySender now accepts const configuration and only creates the spool directory. Worker affinity is unconditional; stream and snapshot addresses come from URLFactory. WebSocket data messages/fragments have no configurable size cap. SRB retains free-space rejection and its 13-byte framing; capacity validation keeps fitting payloads representable by the existing uint32 length (16-byte through 4-GiB power-of-two rings). archiveSegmentRecords was not requested and remains unused by the periodic collector. Updated API callers, regression sources and documentation; Python reference sources were read without modification.

Validation: Intel C++26 Debug and Release application builds passed, as did all 25 currently registered CTest entries per profile. The complete queue executables additionally passed all 18 trade and 27 depth cases in both profiles. RuntimeSimplifyCheck passed existing SRB full/empty, wraparound, ownership, pending-close, zero-allocation and 400,000-record concurrent FIFO checks; added 5-MiB payload coverage through repeated wraparound/full rejection and checked actual thread affinity. Local WebSocket fixtures delivered exact 5-MiB unfragmented and fragmented messages. Local S3 fixtures verified five failed attempts, completed ZIP fallback beside an existing 65-MiB spool file, ZIP CRC/content, signed recovery upload and deletion only after success. DataCollectorCheck passed periodic and final JSON/ZIP draining, concurrent producers and writer failures in both profiles. Logs and offline harnesses are under build/RuntimeSimplify*. Modified C++ passes clang-format (excluding the established benchmark-message line exception); git diff --check passes.

Full RuntimeTest/integration targets remain skipped because ArchiveSegmentStore.cpp is absent. Their historical stream/snapshot URL-override fixtures require revision before reuse; ClientBenchmark now sets its private loopback URL through test friendship. The 10-million-message client benchmark and live Binance/Backblaze services were not run. Existing offline collector harness names were aligned with the current QueuePool name before verification. After the successful validation above, concurrent user edits renamed runtime timeout fields. Before the user asked to retain ownership of those edits, emergencyRetryIntervalS was aligned in RuntimeCfg and the facade, preserving the JSON key. Subsequent build attempts overlapped further user saves and failed on temporarily missing renamed members; no final-build claim applies to that concurrent refactor. Remaining naming edits are left to the user.

## Facade-owned shutdown API - 2026-11-07

Removed the unused stop() methods from SnapshotSrv and EmergencySender. Their constructor parameters and members now borrow stopFlag as const atomic references, matching DataCollector's observation-only contract. BinanceDataSink retains requestStop()/stop() and the existing join order; QueueFeeder still drains configured SRBs before collectorStopFlag is signalled. StreamService retains mutable access for failure propagation. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md. Corresponding Python services and facade were inspected without modification.

Validation: Intel C++26 Debug and Release application builds passed. The existing DataCollectorCheck harness passed in both profiles, covering periodic writes, final feeder/collector draining to JSON and ZIP, concurrent queue production and writer failure propagation. All 18 trade and 27 depth regression cases passed in both profiles. Logs are build/ShutdownBuild{Debug,Release}.log and build/ShutdownCheck{Debug,Release}.log. Modified C++ files pass clang-format; git diff --check passes. Full runtime/integration tests remain unavailable because ArchiveSegmentStore.cpp is absent; snapshot HTTP and emergency upload cancellation were not exercised at runtime. No live services were called.

## Facade thread numbering - 2026-11-04

Assigned t1 to dataCollector, t2 to queueFeeder, t3 to streamSrv, t4 to snapshotSrv and t5 to emergencySender. Updated shutdown joins and the startup-failure producer-completion check to match. Collector shutdown still follows feeder completion. Applied repository formatting to DataSinkFacade.cpp and recorded the mapping in MAP.md. Python was inspected only.

Validation: Intel C++26 Debug and Release application builds passed. The existing DataCollectorCheck harness and all 18 trade / 27 depth queue cases passed in both profiles; logs are build/DataSinkFacadeCheckDebug.log and build/DataSinkFacadeCheckRelease.log. A source comparison confirmed only the requested thread renaming and whitespace changes in the facade. clang-format and git diff --check passed. Full runtime/integration tests remain skipped because ArchiveSegmentStore.cpp is absent; no live service was run.

## Single-line SRB benchmark messages - 2026-11-04

Joined each of the 100 benchmark messages into one raw string literal on one source line, as requested, exceeding the normal 120-column limit. Verified identical payload bytes and order before/after. Intel Debug and Release benchmark builds and CTest passed. The requested array layout takes precedence over clang-format; the column-limit exception is recorded in AGENTS.md.

## Periodic DataCollector - 2026-11-04

Added core/DataCollector.hpp/.cpp with only cfg, queuePool and stopFlag reference members, a constructor and run(). The worker waits cfg.time.fileDurationSeconds, drains each queue's captured count, groups messages into per-market/stream/pair JSON arrays and calls DataWriter directly. The next interval begins after writing completes. Empty cycles create no files. Python basenames, receive timestamp units, same-second collision rejection and Backblaze RAM ZIP/retry/emergency-spool behavior remain. No archive worker or ArchiveSegmentStore was restored; this time-based collector does not use the legacy archiveSegmentBytes/archiveSegmentRecords settings.

DataSinkFacade owns the collector and its thread, uses the shared error guard, and signals its dedicated collectorStopFlag only after QueueFeeder joins. This permits the final drain to include pending SRB records. Queue get/getNowait, empty, qsize and clear/close now share the existing producer mutex. EmergencySender initializes the shared spool budget before constructing snapshot/collector writers. Updated CMake source lists, MAP.md, IMPLEMENTATION.md and the current AGENTS.md contract. Python sources were read only. Concurrent SrbBenchmark/CMake changes and IDE staging were preserved.

Validation: Intel C++26 Debug and Release application builds passed. The offline build/DataCollectorCheck.cpp harness passed in both profiles: no early flush, twelve per-instrument outputs across six queues, exact JSON bytes/FIFO/timestamps, empty final cycles, final draining of 12,000 SRB records through ring wraparound, JSON and ZIP output, concurrent queue producers during periodic collection and writer-error propagation. Independent Python checks verified ZIP CRC/entry names and all 12,000 archived records, plus exact order/count/timestamps for 9,600 records spanning periodic concurrent-queue writes. All 18 trade and 27 depth source regression cases passed in both profiles. Logs are build/DataCollectorBuild.log and build/DataCollectorCheck{Debug,Release}.log. New collector/facade files pass clang-format and git diff --check passes. Historical RuntimeTest/integration sources still require the removed ArchiveSegmentStore and old collector API; the concurrently updated CMake skips those targets. No live Binance or Backblaze request and no performance measurement was run.

## Minimal SRB insertion benchmark - 2026-11-04

Added `test/SrbBenchmark.cpp`, the optional `SrbBenchmark` executable, `srbBenchmark` CTest entry and matching Release CLion run configuration. The fixture contains exactly 100 hardcoded, distinct synthetic Spot combined-stream trade JSONs across ten symbols. It measures the production `SRB::putNowait` loop using two steady-clock reads per 100-message burst, with 1,000 warmup rounds and 10,000 measured rounds. The existing 16 MiB ring is drained outside timing; no concurrent consumer, network, parsing, per-message clock call or benchmark-specific checks are in the measured loop. Minimum, upper median and p99 describe the whole burst, including loop and timer overhead. The same ring advances through wraparound between rounds.

The existing CMake runtime section still references the absent ArchiveSegmentStore.cpp. Added an explicit status message and early return before that section when the file is absent, keeping URL, queue and benchmark targets configurable without restoring the removed implementation. Preserved the user's CMake and collector/queue/facade edits. Updated MAP.md and the optional-target list in AGENTS.md; Python was inspected only.

Validation: Intel C++26 Debug and Release benchmark builds and the exact `srbBenchmark` CTest selection passed. An independent fixture audit parsed all 100 JSONs, checked uniqueness and stream/symbol agreement, and confirmed 166–172 payload bytes per message, 18,182 bytes including SRB metadata per burst, safely within the configured capacity and message limit. Formatting and whitespace checks passed. Final Release run: minimum 1,100 ns, median 1,400 ns, p99 1,900 ns per 100 puts; Debug: 4,600 / 5,600 / 9,400 ns. These are local burst measurements with OS scheduling and reused input, not end-to-end throughput or one-nanosecond accuracy. Full runtime/integration tests remain unavailable during the existing refactor.

## QueueFeeder header/source split - 2026-11-03

QueueFeeder.hpp now contains forward declarations, constructor/run declarations and its three borrowed reference members. QueueFeeder.cpp contains the constructor and complete run implementation with its implementation includes. Added the source to the application and RuntimeTest CMake source lists. The facade API, 64-record bound, affinity, filtering, timestamp conversion and shutdown behavior are unchanged. Updated MAP.md and the existing offline harness includes/link input; preserved other working-tree edits.

Validation: Intel Debug and Release application builds passed. The QueueFeederRunCheck harness linked against the new QueueFeeder.cpp object and passed in both profiles, covering six-ring backlog draining, FIFO/timestamps/CIDs, live ingress with wraparound and termination with inactive rings open. Both production files pass clang-format; git diff --check passes. Full RuntimeTest/CTest remains blocked by the previously removed collector/archive sources.

## QueueFeeder owns its run loop - 2026-11-03

Moved downstream affinity, bounded round-robin polling and producer-completion/draining into QueueFeeder::run(). It retains at most 64 records per configured queue per pass and borrows queuePool, srbPool and runtimeCfg. The facade owns a unique_ptr and its existing thread now only calls queueFeeder->run() inside the shared error guard. Thread joining and failure propagation remain in the facade. No archive worker or output consumer was added. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md; preserved other working-tree changes and left Python untouched.

Validation: Intel application builds passed in Debug and Release. The offline build/QueueFeederRunCheck.cpp harness passed in both profiles: all six closed rings drained backlogs larger than 64 with exact FIFO, timestamps and CID rejection; a live producer sent 2,000 records through ring wraparound; the worker waited for its open producer and terminated after draining while unused rings remained open. Formatting and git diff --check passed for the edited production files. Existing full runtime/CTest sources still depend on the removed collector/archive classes; no live service or archive test was run.

## Bounded round-robin feeder - 2026-11-02

Added header-only SrbToQFeeder with two pool references and `feed(limit = 64)`. One call visits configured queues in queueLookup order and transfers at most the limit from each corresponding SRB; empty queues yield immediately. Rejected CIDs count against the ingress limit. Existing nanosecond-to-Spot-microsecond/Futures-millisecond conversion remains. BinanceDataSink owns the feeder and invokes it on its existing downstream thread, retaining affinity, failure propagation and draining until configured producers finish. Unused rings do not block completion.

QueuedMessage now owns its string; TQ/depth strategies copy accepted payloads so subsequent SRB reads cannot invalidate queued messages. Filtering and switching predicates are unchanged. Added the missing direct StreamType include to QueuePool. Removed the application's references to the already deleted DataCollector and ArchiveSegmentStore, without restoring them or adding archival behavior. Stream messages currently remain in the queues; no concurrent output consumer exists. Updated MAP.md, IMPLEMENTATION.md, AGENTS.md and ClassFlow.mmd. Preserved the user's deletions and other source edits; Python was only read.

Validation: Intel C++26 application builds passed in Debug and Release using existing build/cli with BUILD_TESTING=OFF. The normal BUILD_TESTING=ON configuration is blocked by prior collector/archive removals and the stale DifferenceDepthQueue.cpp path. Compiled and ran the unchanged original queue suites directly against the new production objects: all 18 trade and 27 depth cases passed in both profiles. An offline harness in build/SrbToQFeederCheck.cpp passed in both profiles, covering six-lane bounded service, zero/default/custom limits, rejected-CID accounting, exact payload/FIFO/timestamps, repeated ring wraparound (8,400 records), closed rings with pending records and inactive-lane skipping. Scripts and logs are under build/FeederBuild* and build/FeederCheck*. Changed feeder/facade/message files pass clang-format; git diff --check passes. No live sink, stream archive integration or performance claim is made.

## Expanded class flow diagram - 2026-11-02

Expanded ClassFlow.mmd to show all six named members in each pool and their matching Client streams. Added custom WebSocket transport, URLFactory, the Network function module, archive output, ZIP compression, S3 upload and shared spool-budget relationships after inspecting their C++ implementations. The diagram preserves the empty working-tree DataCollector caveat and reconstructs only its dashed data paths from HEAD. Updated MAP.md; no production sources were changed. Documentation verification checks pool member names/counts and client-to-ring mapping against source, plus whitespace. No application builds or runtime tests are required for this diagram change.

## Minimal class flow diagram - 2026-11-02

Added ClassFlow.mmd with current class names and simplified service, pool and archive relationships. The working-tree DataCollector is an empty class; its previous receive/filter/archive path is explicitly dashed and based on HEAD. Existing source edits were preserved. Checked relationships against C++ sources and inspected the Python facade without modifying it. Documentation-only change; no builds or runtime tests were run.

## Sink status and telemetry counters removed - 2026-11-02

Removed BinanceDataSink::status(), its application/test output and the received, receivedBytes, accepted and overruns counters and increments. BufferOverrun still bypasses reconnect handling and propagates as a fatal failure. Collector tests retain exact archive-content and pending-data checks; integration tests inspect saved records, ordering and connection counts without parsing status output. Updated MAP.md and IMPLEMENTATION.md. Existing working-tree edits were preserved; corresponding Python modules were inspected without modification.

Validation: Intel Debug and Release application/test builds succeeded. RuntimeTest passed in both profiles. IntegrationTest verified 600 saved records for each JSON, ZIP and Backblaze scenario in both profiles, then reproduced the pre-existing reconnect NO_SUCH_FIELD failure; later rotation checks were not reached. StreamSrv and CollectorTest passed clang-format validation; git diff --check passed. No live service calls or performance measurements were run.

## Shared EmergencySender stop flag - 2026-11-02

At the user's subsequent request, EmergencySender now borrows BinanceDataSink::stopFlag by reference, sharing shutdown with the other services. No uploaderStopFlag or private flag remains. Emergency recovery is cancelled when shutdown is requested; final archive/snapshot fallback files remain for the next run. The sink retains thread join order and no longer separately calls EmergencySender::stop(). Updated MAP.md, IMPLEMENTATION.md and existing recovery test calls.

Validation: Intel Debug and Release application/test builds succeeded; RuntimeTest and ArchiveUploadTest passed in both profiles (2/2 each). The unrelated reconnect integration failure recorded below was not retested. Python was not modified.

## EmergencySender owns its stop flag - 2026-11-02

Moved the emergency uploader's atomic stopFlag into EmergencySender and removed the constructor flag reference and BinanceDataSink::uploaderStopFlag. The sink calls EmergencySender::stop() after joining ingress, snapshot and collector workers, preserving shutdown order and cancellation of recovery requests/waits. Updated the existing recovery test runner and MAP.md. The Python facade was inspected; the current Python checkout has no emergency_sender.py source, and was not modified.

Validation: Intel Debug application/test builds passed. RuntimeTest and ArchiveUploadTest passed. IntegrationTest verified JSON, ZIP and Backblaze archive/shutdown scenarios, then failed in the reconnect fixture with NO_SUCH_FIELD. Release application built and changed test sources compiled, but linking RuntimeTest was blocked by an already-running Release RuntimeTest.exe; that process was left untouched, and Release tests were not run. Modified production C++ files passed clang-format validation; git diff --check passed.

## Access section indentation - 2026-11-01

Enabled IndentAccessModifiers and removed the ignored AccessModifierOffset setting. Access labels now sit four spaces inside the class and their members four spaces deeper, including nested classes. Updated MAP.md and AGENTS.md; source files and existing working-tree changes were preserved.

Validation: bundled CLion clang-format accepted the configuration. In-memory formatting of DifferenceDepthQueue.hpp verified outer/nested public labels, private member indentation and an identical second pass. No C++ or CMake files changed, so application builds were not needed.

## Explicit SrbPool ownership - 2026-11-01

Added core/SrbPool.hpp with six explicitly initialized SharedRingBuffer members, an indexed array of borrowed pointers and getSrb(market, streamType). Removed the old Srbs ownership alias and per-ring allocation loop from BinanceDataSink. The sink now owns SrbPool and passes it by reference to StreamService and DataCollector; buffers exist before workers start and remain alive until workers join. All six buffers are allocated, including inactive markets: 96 MiB at the default capacity. Only configured markets start clients, contribute status entries and are polled; unused buffers do not block collector completion. Client/SRB putNowait and release/acquire publication are unchanged.

Adapted collector fixtures to the production pool and added six-buffer mapping/FIFO/timestamp/CID and close/drain checks. The Spot-only backlog fixture leaves inactive buffers open and verifies successful collector shutdown. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md. Preserved concurrent queue-field, initializer-format and RuntimeCfg::maxMsgBytes changes; the JSON maxMessageBytes key remains unchanged. Reapplied pool wiring after a concurrent facade save restored its previous allocation loop. The Python project was inspected but not modified.

Validation: native Intel Debug and Release builds succeeded. Both profiles passed all 49 CTest entries selected with ClientBenchmark excluded (Debug 43.36 s, Release 36.94 s). After the final facade reconciliation, both builds and RuntimeTest/IntegrationTest passed again (2/2 per profile). Source hashes remained unchanged through that final verification. New/edited C++ files and StreamSrv's modified range passed clang-format validation; git diff --check passed. No live service calls or standalone performance benchmark were run.

## Constructor initializer formatting - 2026-11-01

Set BreakConstructorInitializers to AfterColon, ConstructorInitializerIndentWidth to 4 and SpaceBeforeCtorInitializerColon to false. Retained one initializer per line, attached function braces and the 120-column limit, as selected by the user. Updated MAP.md and AGENTS.md; existing source edits were preserved.

Validation: bundled CLion clang-format accepted the configuration. Formatting QueuePool.hpp in memory verified the colon placement, initializer indentation, attached getQueue brace, 120-column limit and identical second pass. No C++ or CMake files changed, so application builds were not needed.

## Explicit QueuePoolDataSink fields - 2026-11-01

Rewrote QueuePool.hpp to match the user's supplied explicit layout: one QueuePoolDataSink class, six named concrete queues and queueLookup pointing to those fields. Removed pool inheritance, the construction loop and stored cfg. Retained the constructor configuration argument only to supply existing TQ/DDQ pair counts. Lookup uses a standard variant of borrowed typed pointers; missing keys return nullptr. Updated the sink, stream service and collector to use the same pool and its queueLookup. Queue members prevent copying/moving, keeping lookup pointers stable. Filtering, rotation, transport and saving-only behavior are unchanged.

Updated existing pool/collector checks to exercise the new lookup, verify each named field's identity and retain independent-output, reconstruction and saved-file assertions. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md. The Python checkout was inspected but left unchanged; the user's supplied layout governs this revision.

Validation: native Intel Debug and Release builds succeeded. All 49 CTest entries selected with ClientBenchmark excluded passed in both profiles (Debug 44.12 s, Release 37.93 s), including RuntimeTest and local archive/WSS integration. Modified C++ files passed clang-format validation; git diff --check passed. No live service calls or standalone performance benchmark were run.

## Python QueuePool and saving-only scope - 2026-11-01

Replaced Lane with the approved QueuePool/DataSinkQueuePool structure from the current Python checkout. One map keyed by (market, streamType) owns all six concrete TQ/DDQ instances; getQueue returns an existing entry or nullptr. A standard variant represents the Python union without a new queue interface. The pool supplies startup pair counts to the existing constructors. BinanceDataSink owns the pool and shares it with StreamService and DataCollector; only configured lanes allocate SRBs. Client -> SRB -> DataCollector -> TQ/DDQ, direct mode changes, atomic completion, source equality predicates, boolean CIDs and the archive worker remain intact.

At the user's subsequent request, restricted this repository to saving. Removed DataListenerFacade, Observer, stream/snapshot callbacks, the listen_only_for_test_purposes enum/configuration value and the archive discard path. QueuePool has no globalQueue or ListenerQueuePool; snapshot output always uses DataWriter. JSON, ZIP and Backblaze remain supported. The legacy standalone TQ/DDQ custom-transport argument and all 45 original queue cases remain unchanged. No listener repository was created and the Python project was not modified.

Collector regressions now compare actual saved JSON bytes, including ordering, timestamps and exact counts. Added pool checks for inactive markets, missing keys, independent queue output and destruction/reconstruction. Replaced the callback-stalled writer fixture with a 2,000-record backlog/archive check; writer failure now uses a file where an output directory is required. Existing integration coverage retains its stalled local upload fixture. Added rejection of the removed listener save target. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md; preserved unrelated working-tree edits.

Validation: native Intel Debug and Release application/test builds succeeded after CMake regeneration. Both profiles passed all 49 CTest entries selected with ClientBenchmark excluded (Debug 43.37 s, Release 37.31 s), including the original 45 queue cases, RuntimeTest, ArchiveUploadTest and full IntegrationTest. Relevant C++ files passed clang-format validation and git diff --check passed. No live Binance/cloud traffic or standalone performance benchmark was run.

## Client server reply handling restored - 2026-11-01

Restored the commented-out non-stream reply handler in Client::poll with explicit user approval. Successful replies are consumed before SRB; serverShutdown, rejection and malformed non-stream JSON propagate to StreamService's existing reconnect path. DataCollector no longer receives those replies or fails on their missing stream field. Direct mutex-protected TQ/DDQ switching, queue-owned didWsSwitch and the allocation-free Client/SRB putNowait path remain unchanged. Removed the temporary working-tree exception from IMPLEMENTATION.md and clarified the Client contract in MAP.md. Preserved other working-tree edits and left the Python project unchanged.

Validation: native Intel Debug and Release application/test builds succeeded. Both profiles passed all 49 CTest entries selected with ClientBenchmark excluded, including the original 45 queue cases, RuntimeTest, ArchiveUploadTest and the unmodified full IntegrationTest. The reconnect fixture confirms ignored successful replies, exactly one reconnect per Spot trade/depth lane on serverShutdown/rejection and all four expected archived records. Repeated local WSS rotations also passed. Changed Client lines passed clang-format validation; git diff --check passed. No live Binance/cloud traffic or standalone performance benchmark was run.

## Direct queue methods with mutex-protected switching - 2026-11-01

Implemented the approved direct StreamService-to-TQ/DDQ interface. Removed QueueFlags.hpp, the request flag, flag pointers and the fourth queue constructor argument. Each queue now owns atomic didWsSwitch; streamLoop receives the concrete queue by reference, calls setSwitchingWsMode directly and consumes completion with an acquire/release exchange. One ordinary mutex per queue protects put and both public strategy setters, plus DDQ's compatibility updatePairsN. Automatic transitions install the continuous strategy under the existing put lock without recursively locking the mutex. The local shared_ptr keeps the executing strategy alive. Original equality predicates, boolean CIDs and all 45 original queue test cases are preserved.

Moved the existing Lane data struct to Lane.hpp and its six-entry ownership array to BinanceDataSink, which constructs queues before sharing them with StreamService and DataCollector. DataCollector now only borrows lanes and forwards messages. Moved apSrbIdx to SharedRingBuffer.hpp; SRB/Client putNowait, archive formats, reconnect CID retention and shutdown draining are unchanged. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md. Preserved concurrent formatter/documentation edits and the commented-out response handling in Client.cpp. The Python reference was read and left unchanged.

Validation: native Intel Debug and Release application/test builds succeeded. Both full CTest selections excluding ClientBenchmark passed 48/49 entries: the 45 original queue cases, URLFactoryTest, RuntimeTest and ArchiveUploadTest passed. RuntimeTest now additionally checks direct mode changes and concurrent setters/put with 1,000 exact messages per queue, followed by a successful cutover; existing six-lane repeated rotations, pending shutdown, stalled writer and failure checks passed. IntegrationTest failed in both profiles at the reconnect fixture with NO_SUCH_FIELD because the concurrently disabled Client reply filter forwards non-stream replies to DataCollector. A temporary copy under build/ omitted only that reconnect block; all its remaining checks, including repeated local WSS trade/depth rotations and ordered archives without duplicates, passed in both profiles. The repository integration test was not weakened. Modified C++ files passed clang-format validation and git diff --check passed. No live Binance/cloud traffic, sanitizer run or standalone performance benchmark was performed.

## Compact template arguments and 120-column formatting - 2026-11-01

Changed ColumnLimit to 120, BinPackParameters to OnePerLine and MaxEmptyLinesToKeep to 2. The bundled AlwaysOnePerLine mode also split template arguments; OnePerLine keeps short std::array types compact, while short function signatures can now fit on one line. Two empty lines after includes are preserved when supplied, not inserted automatically. Added a shared EditorConfig line length and local CLion right/soft margins of 120. Updated MAP.md and AGENTS.md; existing source edits were preserved.

Validation: bundled CLion clang-format 22 accepted the configuration; representative short/long signatures and include spacing passed formatting and idempotence checks. CLion project XML parsed successfully; git diff --check passed. No C++ or CMake changes were made, so application builds were not needed. The live IDE margin was not visually verified.

## Direct TQ/DDQ rotation flags and simpler collector - 2026-11-01

Removed waitForCollector, reconnect/reset flags and drained-ring acknowledgements at the user's request. QueueFlags now contains only setSwitchingWsMode and didWsSwitch. TQ/DDQ consume requests in put and publish switch completion directly through their optional QueueFlags pointer; the original equality predicates, compatibility API and all 45 source test cases remain unchanged. StreamService consumes completion and replaces reconnecting clients with the same CID without resetting the queue. Client::poll now handles server replies directly, outside the unchanged allocation-free putNowait path. Moved the Srbs alias to SharedRingBuffer.hpp so StreamSrv.hpp no longer includes DataCollector.hpp.

Rewrote DataCollector's processing and archive loops around direct receive/filter/forward operations, reducing DataCollector.cpp from 214 to 139 lines. Removed its runtime flag reference, updateQueue, switching state, server reply handling and unnecessary archive-message availability state. It retains metadata validation, immediate materialization of borrowed filter messages, the unbounded owning archive deque, the separate archive worker, idle rotation, failure propagation and shutdown draining. Rotation requests now apply at the next put even with existing SRB backlog; IMPLEMENTATION.md records the loss of a drained connection boundary with reused boolean CIDs. Updated MAP.md and AGENTS.md. The reference Python project was read and left unchanged.

Validation: native Intel Debug and Release application/test builds succeeded. Both profiles passed all 49 CTest entries selected with ClientBenchmark excluded, including the original 45 queue cases, RuntimeTest, IntegrationTest and ArchiveUploadTest. Collector regressions exercise direct flag exchange without DataCollector, four CID rotations on all six lanes with pending data, stop with a pending rotation, a stalled writer, metadata/writer failures and idle archives. Local WSS integration verifies direct Client-triggered reconnects and repeated trade/depth rotations with ordered archives without duplicates. Modified C++ files passed clang-format validation; git diff --check passed. No live Binance/cloud traffic or standalone performance benchmark was run.

## Direct per-lane queue flags - 2026-10-31

Removed QueueFlagsPool and its unused configuration constructor/getFlags lookup. QueueFlags.hpp retains the four atomic boolean requests/acknowledgements and apSrbIdx mapping. BinanceDataSink owns a fixed six-entry QueueFlags array shared by reference with StreamService and DataCollector. Each streamLoop receives its own QueueFlags reference; the collector selects the matching flags directly by SRB index. Collector ownership of TQ/DDQ strategy changes, drained-ring acknowledgements, release/acquire ordering, CID preservation, reconnect and shutdown behavior are unchanged. Adapted the existing collector regressions and updated MAP.md, IMPLEMENTATION.md and AGENTS.md. Preserved the user's DataCollector member renames; the reference Python project was read but not modified.

Validation: native Intel Debug and Release application/test builds succeeded. Both profiles passed RuntimeTest, IntegrationTest and all 45 original queue cases (47/47 each), covering all six lanes, repeated rotations/resets, pending records, shutdown while waiting for acknowledgement and local WSS cutovers with ordered, duplicate-free archives. Modified C++ files/ranges passed clang-format validation; git diff --check passed. No live Binance/cloud traffic or standalone performance benchmark was run.

## Stream loop simplification - 2026-10-31

Removed the write-only isWsOverlapping flag from StreamService; overlapLock continues to serialize rotations. Replaced nextRotation and overlapDeadline with one deadline selected by the presence of newCli. Extracted the repeated best-effort client close into a local closeClient helper for reconnect cleanup and normal shutdown. Cutover still propagates old-client close failures, and collector acknowledgements, CID preservation, handshake checks and fatal overrun/overlap handling remain unchanged. Updated MAP.md and IMPLEMENTATION.md. The reference Python project was read but not modified.

Validation: native Intel Debug and Release application/test builds succeeded. RuntimeTest and IntegrationTest passed in both profiles (2/2 each), covering collector reset/rotation, stop while waiting for acknowledgement, local WSS reconnects and repeated trade/depth rotations with ordered, duplicate-free archives. Modified C++ files passed clang-format validation; git diff --check passed. No live Binance/cloud traffic or performance benchmark was run.

## Formatter spacing and single-parameter signatures - 2026-10-31

Set MaxEmptyLinesToKeep to 1 and disabled forced parameter breaks in function definitions. Single-parameter functions and constructors stay compact, while AlwaysOnePerLine retains vertical signatures with multiple parameters. Updated MAP.md and AGENTS.md. Existing source edits were preserved.

Validation: the bundled clang-format processed function and constructor declarations/definitions and collapsed repeated empty lines; a second pass was identical. No C++ or CMake changes were made, so no application build was needed.

## QueueFlags CID removed - 2026-10-31

Removed QueueFlags::cid and its StreamService assignment. Collector reset now preserves the queue's acceptedCid/notAcceptedCid instead of overwriting them from shared flags. Clients and filters start with accepted CID false, completed rotations synchronize the change through didWsSwitch, and reconnect retains the current CID. The drained-ring reset request/acknowledgement and release/acquire ordering remain unchanged. Extended CollectorTest to reset at startup and after each of four rotations on all six lanes, checking accepted/rejected messages for both CID values and draining pending server replies. Replaced the test-only CID change through reset with a repeated reset preserving the active CID. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md; preserved existing working-tree edits and left the reference Python project unchanged.

Validation: native Intel Debug and Release application/test builds succeeded. Both profiles passed RuntimeTest, IntegrationTest and all 45 original queue cases (47/47 each). Modified C++ ranges passed clang-format; git diff --check passed. No live Binance/cloud traffic or standalone performance benchmark was run.

## Direct console output and removal of continuity files - 2026-10-31

Replaced all remaining console logger calls with direct `std::cout` and removed Logger.hpp, its level enum, formatting and output mutex. Removed StreamService's event lambda, all its calls and the continuity JSONL file stream. Simplified the resulting failure cleanup around the noexcept SRB close. Rotation, reconnect acknowledgements, failure propagation and archive writing remain unchanged. The integration regression now checks that rotation creates no JSONL files while retaining connection-count and ordered, duplicate-free archive checks. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md. The reference Python project remains unmodified.

Validation: native Intel Debug and Release application/test builds succeeded. URLFactoryTest, RuntimeTest, ArchiveUploadTest and IntegrationTest passed in both profiles (4/4 each), exercising local WSS rotations/reconnects, snapshots, archives, upload retries and recovery. Changed-range clang-format and git diff --check passed. No benchmark or live Binance/cloud traffic was run.

## Runtime subscription updates removed - 2026-10-31

Removed runtime subscription updates at the user's request. BinanceDataSink, StreamService and Client no longer expose subscription update methods. Removed the pending command queues, their mutex and validation, the subscription-change reconnect path, empty-lane waiting and the WebSocket text sender used only by Client subscription commands. Stream and snapshot instruments now remain fixed at startup; InstrumentMatrix still supports preparing configuration before construction. Preserved the concurrently restored original command enum and TQ/DDQ compatibility methods; they have no runtime subscription-change caller.

QueueFlags no longer carries pairs, and reconnect resets retain the collector's configured pair list and count. The drained-ring handshake, CID publication, rotation, reconnect and shutdown behavior remain in place. The collector regression now exercises resets with unchanged instruments and both CID values instead of changing/removing/readding instruments. The original 45 queue cases and filtering/equality predicates are unchanged. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md; the reference Python project remains unmodified.

Validation: native Intel Debug and Release application/test builds succeeded. Both profiles passed all 49 CTest entries selected with ClientBenchmark excluded, including RuntimeTest, ArchiveUploadTest and IntegrationTest. After preserving the user's restored compatibility methods and enum, both profiles were rebuilt and passed RuntimeTest plus all 45 original queue cases again (46/46 each). The final source scan found no remaining subscription update API, pending command queue or subscription-change reconnect path. Changed-range clang-format and git diff --check passed. No performance benchmark or live Binance/cloud traffic was run.

## Plain msg/ts/cid transport and boolean connection control - 2026-10-31

Implemented the user's simplification across SRB, Client, StreamService, DataCollector, configuration validation and tests. Removed RecordKind, connection generation fields/counters, MessageHeader, the transport Message wrapper and putControl. SRB now exposes putNowait(msg, ts, cid) and getNowait(msg, ts, cid); get fills output references. Its internal framing is 13 bytes (CID, receive epoch nanoseconds and payload length), copied field by field without struct padding. The preallocated ring, full-ring failure, release/acquire publication and copy-before-reclamation remain intact. Client/SRB put performs no allocation, parsing, clock call, logging, I/O, lock or wait.

QueueFlagsPool now uses boolean rotation/reconnect/reset requests and acknowledgements. StreamService pauses lane polling while the collector drains the existing ring and acknowledges a mode/reset request. Reset parameters (pairs and CID) are published through release/acquire ordering; new socket messages cannot overtake old backlog or reset state. The collector clears the previous rotation acknowledgement before resuming ingress, ignores post-cutover server replies from the rejected CID, and reports errors during overlap explicitly. Waiting ingress stops on the global stop flag. Continuity logs retain timestamp/event and omit the removed connection counter. TQ/DDQ strategies and all 45 original queue cases, archive formats, worker topology, configuration defaults and the reference Python project are unchanged.

Validation: native Intel Debug and Release application/test builds succeeded. Both full 50-entry CTest suites passed, including ClientBenchmark, ArchiveUploadTest and IntegrationTest. RuntimeTest covers full/empty/max-size/variable-wrap rings, pending records at close, 400,000 concurrent ordered records, zero allocations across 10,000 successful/full Client puts, six-lane repeated CID rotations, drained subscription/reconnect resets, removal/readdition of the last instrument, stalled archive writes, worker failures and shutdown while ingress waits for a reset. IntegrationTest now additionally verifies repeated live WSS trade/depth rotations with CID reuse, committed cutovers and ordered archived records without duplicates. After the final rejected-CID server-reply guard, both builds and RuntimeTest/IntegrationTest passed again in both profiles. Formatting and git diff --check passed. Updated MAP.md, IMPLEMENTATION.md and AGENTS.md. No real Binance/cloud traffic, Linux run or performance improvement claim is part of this change.

## Map synchronized with current identifiers and CPU defaults - 2026-10-31

Updated MAP.md for `apSrbIdx`, `Srbs`, `DataSinkCfg::runtimeCfg` and `RuntimeCfg::clientsCpus`, including the unchanged JSON keys and current default logical CPU IDs 2, 4, 6, 8, 10 and 12. Documented the available-CPU requirement when pinning is enabled. This documentation update does not change runtime behavior.

Validation: checked the map against the current source and ran `git diff --check`. The preceding review passed all 50 CTest entries in both native Debug and Release profiles; no tests were rerun for this documentation-only update.

## Spool budget initialized by EmergencySender - 2026-10-30

Moved shared spool-budget creation from BinanceDataSink into EmergencySender. Its constructor now accepts a mutable DataSinkCfg, initializes a missing budget and shares it with its own configuration copy while retaining an existing budget. The sink constructs EmergencySender before the collector and snapshot service so their configuration copies use the same counter. Archive/recovery test runners now initialize their budgets through EmergencySender too. Preserved the user's runtimeCfg, thread-name and other in-progress changes; Python was read but not modified.

Validation: native Intel Debug and Release application/test builds succeeded. RuntimeTest, ArchiveUploadTest and IntegrationTest passed in both profiles, covering fallback ZIPs, startup spool accounting, budget exhaustion, recovery, snapshots and the complete local sink. EmergencySender formatting and `git diff --check` passed. No live cloud traffic or benchmark run was needed for this ownership change.

## ClientBenchmark included in All CTest - 2026-10-30

Registered `ClientBenchmark` in CTest using the existing `RuntimeTest --benchmark-client` command. CLion's existing `All CTest` suite now includes it. The test has a 600-second timeout and `RUN_SERIAL` enabled to avoid concurrent CTest workloads during its approximately 6.2 GiB allocation and timing. No benchmark implementation or Python changes were needed.

Validation: native Intel Debug and Release builds succeeded; both generated CTest suites contain 50 entries with the expected benchmark command, timeout and serial property. The new CTest entry passed in Debug (22.57 seconds) and Release (22.98 seconds). These are complete test durations, not measured message throughput. An initial Release configure encountered a transient Ninja recompaction permission error; rerunning succeeded. Other test entries were not rerun for this registration-only change. `git diff --check` passed; the live CLion GUI was not exercised.

## CLion ClientBenchmark run configuration - 2026-10-29

Added a shared `ClientBenchmark` CMake application run configuration alongside the existing application configuration. It selects Release, builds RuntimeTest before launch and passes `--benchmark-client`. Validated XML, target/profile/argument mapping and git diff --check. No CMake or C++ changes were required for this configuration addition; the benchmark was already validated in both profiles as recorded below. The live CLion GUI was not exercised.

## C++ Client receive benchmark - 2026-10-29

Added `test/ClientBenchmark.cpp` to the existing RuntimeTest executable, invoked with `--benchmark-client`. The fixture prepares 10 million unique 224-byte trade JSON payloads as WebSocket frames in RAM, warms up with 100,000 messages, then measures three complete transfers through the production TCP/WebSocket/Client path into SRB. A 4 GiB test ring holds every record without a concurrent consumer; no silent full-ring rejection is counted as processing. Timing ends after the poll containing the last successful publication. Full payload/order/header/count verification and draining happen after timing. The test needs approximately 6.2 GiB RAM plus overhead. No new target, dependency, Python code, production behavior, default capacity or application CLI change was added. A single test-friend declaration gives the benchmark read access to SRB publication position once per poll without adding production message counters or callbacks.

Validation: Intel application/test builds succeeded in both native Debug and Release profiles; RuntimeTest CTest passed in both. Each profile completed the warmup and all three 10-million-message benchmark runs with exact ordered payloads, valid headers, zero dropped records and an empty final ring. Formatting and git diff --check passed. Other CTest entries were not rerun for this benchmark-only addition; Linux was not built or executed.

Final Release measurement on Windows x64 / Intel Core i9-13980HX / Intel oneAPI 2025.3.1, using OS scheduling without affinity: 6.836752 s, 6.474812 s, 5.600463 s. Median: 6.474812 s, 1,544,446 messages/s, 329.93 payload MiB/s. The Debug run also verified all records (3.391594 s, 2.834728 s, 2.935257 s); those times are not an optimization comparison. Sender throughput, scheduling and background/thermal conditions were not isolated, so these results do not establish an intrinsic Client CPU limit or a Release/Debug speed ranking. The benchmark includes local TCP delivery, WebSocket parsing/UTF-8 validation, production timestamps and SRB copies, excludes setup/handshake/verification, and does not include TLS, TQ/DDQ, a concurrent reader or archiving. Run Release without a debugger and with other workloads idle; retain all three results rather than reporting only the fastest. Scope and invocation are documented in IMPLEMENTATION.md and MAP.md.

## Minimal byte-ring transport and collector redesign - 2026-10-28

Implemented the approved redesign: one 16 MiB SPSC byte ring per market/stream lane, shared by old/new Client objects on their existing ingress thread. Removed Slab, MsgRef, BatchRef, separate SpscRingBuffer, batching, recycle/completion queues and free lists. SharedRingBuffer now uses a preallocated byte array, masked indices and release/acquire publication; its put path and the new Client forwarding method allocate nothing and perform no JSON parsing, clock call, logging, I/O, locking or waiting. Full rings return false and fail ingress explicitly rather than overwriting unread bytes.

The collector busy-polls one record per lane per pass, copies into a reusable owning receive string, invokes the unchanged TQ/DDQ strategies and immediately drains their existing getNowait methods. Accepted strings enter one mutex-protected, intentionally unbounded std::deque owned by the collector. The existing archive thread removes individual messages and releases the mutex before all writes/uploads/observer calls. Its timed condition-variable wait preserves idle rotation. ArchiveSegmentStore accepts already timestamped JSON and the original raw-size-plus-32 accounting cost, retaining format, units and segment boundaries. Shutdown drains the rings, filters and deque before flushing/joining; writer failure propagates without waiting for producers to close their rings. Server reply parsing moved from Client into the collector; generation-specific signals preserve reconnect behavior and errors during overlap fail explicitly.

Replaced slab/batch/drain configuration with srbCapacityBytes; obsolete JSON settings are rejected. Receive/byte counters moved to the collector and now count consumed stream messages, ingress owns overrun counts, and slab high-water telemetry was removed. Client changes are limited to forwarding; the TQ/DDQ implementations and their original 45 tests, WebSocket, EmergencySender, SnapshotSrv, application entry point and reference Python project are unchanged. The unbounded archive deque can exhaust process memory under prolonged slow uploads; that is the explicitly selected v1 policy, independent of the bounded ingress and disk spool.

Validation: Intel Debug and Release application/test builds succeeded; both passed all 49 CTest entries. Extended RuntimeTest with byte-ring full/empty/max-size/variable-wrap checks, source-buffer reuse, 400,000 concurrent records, and thread-local allocation interception proving zero allocations across 10,000 Client put/full-SRB cycles and control publication. Collector tests verify all six lanes, unchanged trade/depth equality switching, cancellation, reconnect, stale generations, subscription changes, exact timestamped output, a blocked writer while 2,000 records drain into its deque, writer/overlap failure shutdown, and idle JSON rotation. Configuration tests check valid capacity, removed settings and invalid power-of-two/message bounds. Updated tests were rerun after the final fixture/configuration additions.

Re-enabled IntegrationTest through a timed sink runner in RuntimeTest without changing the application CLI. The loopback fixture verifies 600 records across six WSS lanes for each JSON/ZIP/Backblaze target, fragments, 300 KB messages, snapshots, ZIP/CRC, independent SigV4, multipart abort/cancellation and retries. It additionally keeps sockets open after serverShutdown/rejection and verifies exactly one collector-triggered reconnect per Spot trade/depth lane, ignored subscription acknowledgements and four archived records across the two generations. ArchiveUploadTest retains the existing archive naming, collision, timestamp, RAM-upload/retry/spool recovery and snapshot regressions. No real Binance or authenticated cloud traffic was used.

A separate pinned Release run of RuntimeTest --benchmark transferred 400,000 records / 217,297,600 payload bytes in 0.181947 s (2.19844M records/s). Sampled successful put p50/p99 were 100/200 ns; receive p50/p99 were 439,600/9,714,100 ns. This includes clock instrumentation, payload copy/checks, full-ring producer retries and deliberate consumer pauses. It is an in-memory diagnostic baseline, not end-to-end sink throughput, a comparison with the previous differently instrumented benchmark, or a fastest-queue claim. Formatting and git diff --check passed. Linux, production soak and live cloud behavior remain unverified.

## Channel index helper rename - 2026-10-27

Renamed the channel index helper to `apChannelIdx` at the user's request, including all callers in QueueFlagsPool, Client, StreamService, DataCollector and BinanceDataSink. Index mapping and runtime behavior remain unchanged. Consulted the Python queue flags module without modifying it.

Validation: Intel Debug and Release builds and RuntimeTest passed in both profiles; `git diff --check` passed.

## Plain Python archive names and removal of manifests - 2026-10-26

Removed random archive session IDs, numbered windows/parts and all archive manifest generation/upload/recovery code. Stream archives now use the original Python basename ending at the UTC second timestamp; their ZIP entries use that same basename plus `.json`. Removed manifest-only receive/generation fields, the part map, metadata serialization, the writer's metadata argument/upload state, local `manifest_*.jsonl` files and EmergencySender's `uploads.jsonl` receipts. EmergencySender now uploads and removes standalone ZIPs, including existing old-format ZIP names without sidecars. Existing bucket objects and local files were not deleted or renamed.

Retained RAM ZIP creation, five attempts with identical bytes, disk fallback only after exhausted retries, delayed recovery, disk budgets and archive byte/record limits. The archive keeps its last filename per key and explicitly rejects a repeated same-second name to prevent overwriting that archiver's prior cloud object. Second-resolution names are not unique across separate processes/restarts. Timed rotation now schedules the next flush from completion time, as Python does. Client/stream threads, collector, queues and shutdown ownership are unchanged; no crash dump was added. Python source remains unmodified.

Validation: Intel Debug and Release application/test builds succeeded and each passed all 48 registered CTest entries. Updated ArchiveUploadTest verifies exact Python filename shape, no extra objects/files, all ten records across two instrument archives with receive timestamps, local JSON/ZIP output, same-second collision rejection, timed rotation (four ZIPs/twelve records), byte-identical retries/fallback, failed recovery retention, successful deletion, old-name ZIP recovery without sidecars, snapshots, multipart upload/abort/recovery, spool exhaustion and absence of destructor dumps. Removed obsolete manifest assertions from the historical IntegrationTest runner; its incompatible application CLI remains untested. Formatting and `git diff --check` passed. No live Binance/Backblaze operation, Linux run or performance claim is part of this validation.

## Backblaze ZIPs in RAM with emergency-only disk fallback - 2026-10-26

Changed Backblaze stream archives and snapshots to upload completed ZIPs directly from RAM. The existing archive worker collects owned per-instrument JSON until a time/byte/record boundary, then compresses and uploads segments sequentially. DataWriter compresses once, retries using the same ZIP bytes up to five times and only writes them to `savePath/spool` after exhausted upload retries. Stream manifests also upload from RAM; manifest failure retains the ZIP and sidecar for recovery. Successful primary uploads create no local archive or manifest files. Local JSON/ZIP targets retain incremental disk output.

EmergencySender now waits `retryIntervalSeconds` before each recovery pass, including startup, matching Python. Failed recovery retains files; successful ZIP and required manifest uploads remove them and release disk reservations. Memory and file uploads share the existing single/multipart implementation, including completion-body checks and abort. Client threads, StreamService, collector, SPSC queues, ownership and application lifecycle were not changed. No crash-time memory dump or destructor-triggered archive flush was added. The reference Python project was not modified.

The tradeoff is explicit: Backblaze JSON segments now occupy RAM per active instrument/stream, plus the currently compressed ZIP and independent snapshot data. Primary uploads/retries occupy the archive/snapshot worker and may delay shutdown; a long outage may exhaust the unchanged ingress queues and trigger their explicit failure. These limits and the emergency disk budget are documented in IMPLEMENTATION.md.

Validation: Intel Debug and Release application/test builds succeeded; both passed all 48 registered CTest entries. Added ArchiveUploadTest using the existing RuntimeTest executable and a loopback S3 fixture with independent SigV4 verification. It checks six sequential stream parts across two instruments, all ten records and receive timestamps, ZIP CRC/JSON, no local archive/manifest files during successful uploads or retry, byte-identical retries/fallback, five-attempt exhaustion, exclusive fallback publication, delayed recovery and removal, failed recovery retention, manifest failure after successful ZIP upload, spool exhaustion, snapshot success/fallback, ZIPs above 8 MiB with multipart assembly, HTTP-200 completion errors with five aborts, and recovery using file multipart upload. Destroying an unflushed store creates no files or requests. EmergencySender shutdown interrupts its interval wait. No real authenticated B2 upload, Linux/Vultr run, throughput measurement or production soak was performed.

## Configuration-selected environment file - 2026-10-26

Added optional JSON `envFile` support to `DataSinkCfg::fromFile`. The example selects `C:/Users/daniel/Documents/env/binance1-test.env`; `saveTarget` remains `json`. Relative file paths resolve against the JSON directory. The reader loads the four original Backblaze variables directly into blob parameters without changing process environment variables or printing secrets. Explicit JSON endpoint/bucket values take precedence over file values; process variables fill missing fields. Unreadable/malformed files fail explicitly. Backblaze validation adds HTTPS to bare B2 S3 hostnames, matching the existing local credential files. Parsing details and precedence are documented in IMPLEMENTATION.md.

Extended the existing RuntimeTest executable with configuration behavior checks and a network-free `--check-config` mode; its CMake source list now includes DataSinkCfg.cpp. Intel Debug and Release application/test builds succeeded, and each passed all 47 offline CTest entries. Checks cover relative/absolute paths, UTF-8 BOM, CRLF, comments, export, literal quoted credentials, duplicate assignments, JSON overrides, malformed/missing files, empty secrets, repeat validation, unchanged process environment and omission of secrets from configuration/error output. Both variants also passed with a competing parent-process access key, confirming file precedence. Formatting and `git diff --check` passed.

Both actual `binance1-test.env` and `binance1-prod.env` passed configuration loading and S3 client construction in both variants, using temporary Backblaze configurations under ignored build output. No network requests or uploads were made, so bucket permissions and credential validity against Backblaze remain unverified. Neither environment file nor the Python project was modified. A concurrent user change setting `runtime.snapshots` to false in the example was preserved.

## Python-style console logging - 2026-10-26

Follow-up: added a TODO at `logMessage` to move formatting/output off ingress threads, use nonblocking event handoff with an explicit overflow policy, and measure receive-path overhead so logging does not block Client reception. This is a comment-only follow-up; runtime behavior is unchanged and no rebuild was needed.

Added a dependency-free console logger matching Python's UTC `YYYY-MM-DDTHH:MM:SS.mmmZ [source         @  PID] LEVEL -- message` layout. INFO uses stdout, preserving normal CLion banner coloring; WARNING/ERROR use stderr. A shared mutex serializes complete records, including multiline logo/config output. Service labels replace Python process names while the PID identifies the actual single C++ process. This change adds no file logger or log rotation.

The sink logs its optional logo and pretty-printed validated configuration, including runtime settings. Blob connection parameters remain omitted, matching Python's `repr=False`; endpoint override values are masked. Clients log market/stream Starting and Closing. Stream rotation logs `started changing ws` and `websockets switched successfully` after the existing generation acknowledgement and old-client close. Existing continuity, writer, snapshot, URL-warning and main output now uses the same logger. Queue predicates, ownership and archive formats are unchanged. The current main's signal handlers, wait loop and failure handling were preserved.

Validation: Intel Debug and Release application/test builds succeeded, and each passed all 47 offline CTest entries. A temporary harness in ignored `build/logging-check/` linked each configuration's production objects and exercised six local loopback WebSocket feeds with one-second rotation. Both runs verified start/close balance, successful rotation for all six lanes, graceful sink stop, positive accepted counts (1,781 Debug / 1,759 Release), no overruns and no worker failure. Output checks verified UTC timestamps against wall time, actual PID, severity/stream routing, 160 concurrent multiline records without interleaving, logo enabled/disabled, configuration output and omission of credential sentinels/endpoint URLs. This was a local listen-only fixture, not a live Binance, archive-performance or cloud test. Formatting and `git diff --check` passed. Python source was not modified.

## Missing CLion test executables - 2026-10-26

Both native CLion caches had `BUILD_TESTING=OFF` while stale CTest registrations remained. `URLFactoryTest.exe` was absent, and `build/clion-release` also had `CMAKE_BUILD_TYPE=Debug`. Added explicit `-DBUILD_TESTING=ON` to both shared profiles, reconfigured each native directory with its correct build type and built the application plus all four regression executables. No C++ or Python source changes were needed.

Validation: Debug and Release builds succeeded; each native directory passed all 47 offline CTest entries, including URLFactoryTest. The existing incompatible CLI-based IntegrationTest was excluded as documented below. Verified cache values, shared-profile XML and `git diff --check`. Reload the CMake project in CLion to pick up the shared profile changes; the live GUI was not exercised.

## Deterministic multiline declaration formatting - 2026-10-26

Changed `.clang-format` to four-space indentation and continuation indentation, matching the Python reference's spaces rather than literal tabs. Adjusted access modifiers to remain aligned with the enclosing class. Set `ColumnLimit: 10000` instead of zero: with the bundled JetBrains clang-format 22.0.0git, zero preserved the first declaration parameter on the opening line despite `BinPackParameters: AlwaysOnePerLine` and `AlignAfterOpenBracket: BlockIndent`. The high nonzero limit produces the requested separate parameter and closing-parenthesis lines without imposing a normal line-length limit.

Validation: all three supplied constructor layouts produced the exact expected four-space output for both `.hpp` and `.cpp`; a second formatting pass preserved each result. The actual `data_sink/DataSinkFacade.hpp` parsed successfully without rewriting it. `git diff --check` passed. No source files, Python files or build settings were changed; compilation was not needed for this formatter-only change.

## Exact Python queue test port - 2026-10-26

Added all 18 cases from Python `test_trade_queue.py::TestTradeQueue` and all 27 cases from `test_difference_depth_queue.py::TestDifferenceDepthQueue`, including the original 1,000-run benchmark. The C++ files retain every original `test_*` name, typo, test order, assertion and scenario. CTest exposes the class-qualified names individually, with ordered dependencies; running either executable without arguments executes its whole suite in source order. No new testing framework or dependency was added.

Input data was extracted directly from the source syntax tree. An independent comparison of the resulting C++ literals verified 64 TQ JSON strings (23,266 bytes) and 271 DDQ JSON strings (217,251 bytes), byte for byte, including original indentation and trailing whitespace. This includes all 129 event-timestamp samples. All 102 source assertions and six expected-exception checks are present. The audit also checked method declaration order, executable registration order and CTest names/order against Python. Source quirks, such as repeatedly compacting the same message in the DDQ full-window test, are retained.

Reference files under `C:/Users/daniel/PycharmProjects/Binance-Data-Processor/binance_data_processor/test`:

- `test_trade_queue.py`: SHA-256 `6044c9f3e0310e4bb944945747d897dd7a4bf80235fc00199d391a96d8f77708`.
- `test_difference_depth_queue.py`: SHA-256 `73867e0e601ccaf8b8df7df1c80bc27196789a659c1ada1b072c6542a8ceaa5e`.

The first C++ run exposed the existing `clearInstances()` incompatibility: 39 cases failed because the C++ implementation rejected clearing registrations with live objects. Both queues now keep mutex-protected address registries, allow the Python reset operation and unregister only their own address on destruction. Added the source exception type and optional borrowed `globalQueue`/`srb` identity used by the custom-transport tests. The data filtering and switching predicates needed no changes. C++ ownership differences and test-helper adaptations are documented in IMPLEMENTATION.md.

Validation on the existing Intel oneAPI toolchain:

- The original Python tests passed: 45/45, using the reference virtual environment with bytecode and pytest cache writes disabled. The Python project was not edited.
- Debug and Release application/test builds succeeded without compiler warnings; queue tests compile with `/WX`, and `/UNDEBUG` follows `/DNDEBUG` in Release.
- Debug and Release each passed 47/47 selected CTest entries: all 45 queue cases plus URLFactoryTest and RuntimeTest. The latter exercises full/empty/wraparound, concurrent payload ownership and partial final batches.
- Both queue executables also passed their entire suites in one process in each configuration, exercising registry cleanup between cases. Parallel CTest (`-j 4`) preserved the exact 45-case start order in both configurations.
- Formatting and `git diff --check` passed. Changes to `core/Logo.hpp` and `data_sink/DataSinkFacade.cpp` appeared independently during the work and were preserved.

The existing IntegrationTest was excluded because it requires the removed command-line configuration/timed-run interface. No live network, cloud, production soak or new throughput claim is part of this validation. The source benchmark checks the same six messages and assertions over 1,000 iterations; its timing is not an end-to-end sink benchmark.

From the initialized compiler terminal, configure and build as documented below, then run just these 45 cases:

```powershell
ctest --test-dir build/cli -C Debug -L 'TradeQueue|DifferenceDepthQueue' --output-on-failure --no-tests=error
ctest --test-dir build/cli -C Release -L 'TradeQueue|DifferenceDepthQueue' --output-on-failure --no-tests=error
```

To include the existing offline regression executables, use `-E '^IntegrationTest$'` instead of the label filter. Tests are self-contained: neither the reference Python checkout nor generated files in `build/queue-port` are required to compile or run them.

## Header formatting fix — 2026-10-26

Corrected the local formatter executable path in both `.idea/editor.xml` and `.idea/codeStyles/Project.xml`; both pointed to the `.clang-format` style file instead of CLion's bundled `clang-format.exe`. The existing C++ style also covers `.hpp` headers without additional extension rules. Both local settings files remain ignored by Git.

Validation: both XML files parse, a deliberately unformatted sample produces identical output for `.hpp` and `.cpp`, the formatted header passes `--dry-run --Werror`, and the formatter processes `core/QueuedMessage.hpp` successfully. Source files were not rewritten. No build settings changed; no compilation or live CLion GUI validation was performed.

Status: 2026-10-26. The v0.2 FIXED-7 sink/listener pipeline is implemented. Historical scaffold work is retained below.
The user has changed the target's requested language standard from C++20 to C++26.
Working rules: [AGENTS.md](AGENTS.md). Structure and contracts: [MAP.md](MAP.md).

## Implemented

- Directory scaffold, `bin/Main.cpp`, four enums and five configuration structs.
- URL factory for snapshot/stream addresses, original ASCII logo, and declaration-only sink/listener facades.
- `utils/FileUtils` generates archive base filenames with the Python naming format and UTC timestamps.
- One `UnhumanBinanceDataProcessor` target and one CLion run configuration.
- Ordinary CLI CMake commands and two native CLion profiles; no imported project presets.
- Two enabled shared CLion build profiles, `Debug` and `Release`, using the same `Intel C++` toolchain.
- Intel oneAPI `icx-cl`, C++26 requested by CMake, system `Threads::Threads` target.
- PascalCase/camelCase rules, preservation of Python names and a preference for simple code.

The list above describes the initial scaffold. Current implementation includes WebSocket/TLS transport, REST snapshots, worker threads, SPSC/slab ownership, streaming JSON/ZIP64, bounded Backblaze upload/retry and sink/listener facades. Configuration validation, environment loading and output-directory creation are implemented. See [IMPLEMENTATION.md](IMPLEMENTATION.md) and the v0.2 evidence section below. There is no scraper; it is outside the architecture's scope. The source Python project remains unchanged.

## Building

The project requires CMake >= 3.25. The current C++26 target also requires a CMake/compiler combination that recognizes that language mode.
The verified installation uses CMake 4.1.2 and Intel oneAPI 2025.3.1.
Ninja and the MSVC/Windows SDK x64 environment are required.

Run from the repository root in a terminal initialized for both oneAPI and MSVC, with `cmake`, `ninja` and `icx-cl` on PATH:

```powershell
$env:CXX = "icx-cl"
cmake -S . -B build/cli -G "Ninja Multi-Config"
cmake --build build/cli --config Debug
cmake --build build/cli --config Release
Push-Location bin
try {
    & ../build/cli/Debug/UnhumanBinanceDataProcessor.exe
    & ../build/cli/Release/UnhumanBinanceDataProcessor.exe
} finally {
    Pop-Location
}
```

Ninja Multi-Config generates both CLI variants in one build directory.

### CLion

Shared profiles live in `.idea/cmake.xml`; both are enabled and reference the existing `Intel C++` toolchain.
`.idea/misc.xml` identifies the project root as a CMake workspace.
The shared run configuration selects `Release` by default and uses `bin/` as its working directory.

After receiving the configuration files, reload or reopen the project.
If CMake has not been loaded, right-click the root `CMakeLists.txt` and select **Load CMake Project**.
Use **Settings → Build, Execution, Deployment → CMake** to inspect the enabled **Debug** and **Release** profiles.
Select the **UnhumanBinanceDataProcessor** CMake run configuration and choose its build profile; the temporary **Main.cpp** entry runs a single file and does not represent this CMake target.

The native CLion profiles use Ninja with separate `build/clion-debug` and `build/clion-release` directories.
Both shared profiles explicitly enable `BUILD_TESTING=ON`. Build the test targets before running CTest; configuring alone does not produce the executables. In an initialized compiler terminal, the URL regression can be rebuilt and run with:

```powershell
cmake --build build/clion-debug --target URLFactoryTest
ctest --test-dir build/clion-debug -R '^URLFactoryTest$' --output-on-failure --no-tests=error
cmake --build build/clion-release --target URLFactoryTest
ctest --test-dir build/clion-release -R '^URLFactoryTest$' --output-on-failure --no-tests=error
```

There is no project preset file to import. CLI builds use `build/cli` independently of the IDE profiles.
Other machines need a toolchain named `Intel C++`, or an updated toolchain selection in the profiles.

References: [CLion shared profiles](https://www.jetbrains.com/help/clion/cmake-profile.html), [loading CMake](https://www.jetbrains.com/help/clion/reloading-project.html), [preset import](https://www.jetbrains.com/help/clion/cmake-presets.html).

## Optimization flags

- Debug: `/Od`, `/Zi` and linker debug information; no `/O3` or `/QxHost`.
- Release: `FLAGS_INTEL` contains `/O3` and `/QxHost`. The result targets the compilation host's CPU instruction set and is not a universal binary for older CPUs. [Intel: QxHost](https://www.intel.com/content/www/us/en/docs/dpcpp-cpp-compiler/developer-guide-reference/2025-1/xhost-qxhost.html).
- Both variants: `/fp:precise`, `/Qopt-streaming-stores:never`, `/W4`, `/EHsc`.
- `/fp:fast`, `/Qftz`, `/Qfast_transcendentals` and `/Qimf-arch-consistency:false` are omitted: there is no workload yet that justifies changing FP semantics. Multithreading alone does not prohibit fast-math. [Intel: FP models](https://www.intel.com/content/www/us/en/docs/dpcpp-cpp-compiler/developer-guide-reference/2025-2/fp-model-fp.html).
- `/Qopt-streaming-stores:always` is omitted because it requires analysis of memory fences. Planned shared queues retain ordinary cached stores; correctness still depends on atomics and the publication protocol. [Intel: streaming stores](https://www.intel.com/content/www/us/en/docs/dpcpp-cpp-compiler/developer-guide-reference/2023-0/qopt-streaming-stores-qopt-streaming-stores.html).
- We do not force `/Qansi-alias`, `/Qunroll`, `/Qopt-zmm-usage:high`, `/Qopt-prefetch`, `/Qvec-threshold:0` or `/Qoverride-limits`. Additional assumptions and heuristics need measurements on a real workload. There is no separate `FLAGS_INTEL_NUCLEAR` set.

## Initial validation — 2026-10-25

Historical validation of the initial C++20 scaffold on Windows x64: Intel oneAPI 2025.3.1, MSVC/Windows SDK from Visual Studio 2022 Community, CMake 4.1.2 and Ninja 1.12.1 bundled with CLion 2025.3.2.

- `cmake --preset intel`: configured successfully and found `Threads::Threads`.
- Debug and Release builds completed without compiler or linker warnings.
- Both initial executables ran from `bin/` with exit code 0, reporting one example pair and a 180-second file duration. The user subsequently replaced this demo with a minimal text-printing main.
- Debug produced `UnhumanBinanceDataProcessor.pdb`; compile commands contained `/Od` and `/Zi`, without Release flags. Release contained `/O3`, `/QxHost` and `NDEBUG`.
- Preset JSON and run-configuration XML parsed successfully.
- No debugger, CLion GUI, network integration, queue tests or benchmarks were exercised during that validation.

## Documentation and Git — 2026-10-25

- README includes both images from the Binance Unfazed README, preserving the original GitHub URLs and identifying their source in the Screenshots section.
- README was adapted from `CPlusPlusBinanceUnfazedOrderBook` (Binance Unfazed with a Python API). Its description and code examples cover this C++ scaffold; performance claims from the other project were not transferred.
- `.gitignore` covers build/compiler output, local IDE settings, runtime dumps, logs, environment files and caches. Shared `.run/` files, sanitized environment templates, `dump/.gitkeep` and fixtures outside output directories remain visible. The later CLion fix also preserves `.idea/cmake.xml` and `.idea/misc.xml`.
- Earlier validation: `git check-ignore --no-index` verified 35 ignored/retained paths; local README links and `git diff --check` passed. Documentation-only changes did not trigger another compilation.

## Configuration and command enums — 2026-10-25

Added `SaveTargetEnum` and `CmdRegEnum` from the current Python enums.
`DataSinkCfg.saveTarget` now uses `SaveTargetEnum::Json` instead of a string.
Both enums provide `toString` with the original textual values; command execution remains unimplemented.

Their headers and the README configuration example passed compiler checks with `/Zs /W4 /WX`.
Debug and Release built without warnings and ran with exit code 0.
The user's simplified `Main.cpp` only prints text, so execution did not exercise configuration; that was checked separately by the compiler.
The user's edits to `Main.cpp` and CMake were preserved. `git diff --check` passed.

## English documentation and CLion configuration — 2026-10-25

Translated AGENTS.md, MAP.md and this file into English.
Inspection found no CMake workspace declaration or enabled native CMake profiles in the project's IDE settings.
The shared run configuration referred to lowercase `debug`, while the available IDE run list contained a temporary single-file launch and an unresolved CMake target.

Added the workspace declaration and shared Debug/Release profiles, selected the existing Intel C++ toolchain, and updated the run configuration to match `Debug`.
The CLI preset also identifies the Intel C++ toolchain for optional CLion import.
The user's C++26 change is preserved.

A default local Debug profile appeared in the IDE workspace during the work. Its compiler, toolchain and build-directory settings were aligned with the shared Debug profile because local profiles take precedence over shared profiles with the same name.

Validation: both native profile configurations were read directly from XML, configured, built and launched successfully with exit code 0. Both CLI preset variants also built and ran successfully. Compiler commands use `-Qstd=c++26`; Debug has symbols and no Release flags, while Release uses `/O3 /QxHost`. No compiler/linker warnings. This validates the profile build commands, not the GUI selector or a live debugger session; reload the CMake project in CLion to apply the IDE changes.

## URL factory, logo and facade outlines — 2026-10-25

- Ported `URLFactory` with `getDifferenceDepthSnapshotUrl` and `getStreamUrl`, preserving the Python URLs for valid input across all three markets. Added explicit exceptions for unsupported market/stream types, missing pairs and non-positive snapshot limits. Above-maximum positive limits still produce a warning and are preserved, matching the source behavior.
- Added `core/Logo.hpp` with `binanceArchiverLogo`, preserving the Python banner apart from trailing line whitespace.
- Added `DataSinkFacade.hpp` and `DataListenerFacade.hpp` with constructor/lifecycle declarations and TODOs only. No service, thread, observer or shutdown implementation was added. The user's `Main.cpp` was not changed.
- Added the new files to the existing CMake target without extra dependencies or executable targets.
- Validation: Debug/Release builds and launches succeeded. A temporary offline harness in ignored `build/` passed 25 checks in each mode: 15 exact URL comparisons against isolated source Python class definitions, nine invalid-input checks and one logo comparison. Both facade headers compiled with the harness. Checks remain active under `NDEBUG`; compiler checks used `/W4 /WX` and `/Qstd=c++26`.
- No Binance requests were made. Source endpoint behavior was preserved; this is not validation of live service availability or every symbol. Spot URL conventions were cross-checked against the [official Binance WebSocket documentation](https://github.com/binance/binance-spot-api-docs/blob/master/web-socket-streams.md).

## Git ignore maintenance — 2026-10-25

Extended `.gitignore` for CMake/CTest/CPack output, downloaded build dependencies, C++ module caches, incremental compiler/linker files, profiling output and named environment variants such as `private.env.production`.
Source directories (including `bin/`), shared CLion configuration, `.run/`, environment templates and JSON/CSV/ZIP fixtures remain visible.
Validation: `git check-ignore --no-index` passed for 75 representative paths; `git ls-files -ci --exclude-standard` found no tracked files requiring removal from the index. No files were staged or removed.

## README cleanup — 2026-10-25

Removed the Project layout and Development sections, their navigation links and the final attribution at the user's request. Replaced the introductory port description with the user's exact alpha-version text reporting 6 950 000 msg/s on an i9-13980hx. This is user-supplied README copy, not a benchmark run or independently verified result from this session.

Removed the requested Scope section, post-run notes, CLion instructions and the introductory Binance Unfazed caption from README.
Added all four images from the remote Python Data Processor README, including the older Binance-Archiver image link as clarified by the user. The two existing order book images remain, giving six images in total.
Verified the source Markdown URLs and local documentation links. Direct image HEAD requests returned HTTP 403 in this environment, so image rendering was not verified. No code or build settings changed.

## Preparing the scaffold commit — 2026-10-25

- Added `.gitattributes`: normalized LF text, CRLF for `.bat`/`.cmd`, and binary treatment for common assets/fixtures.
- Restored Debug beside Release in shared `.idea/cmake.xml`, so the application run configuration can resolve its default profile on a fresh checkout.
- Promoted the 25 temporary checks to `test/URLFactoryTest.cpp` with a committed logo fixture. Golden URLs remain independent expected outputs captured from Python; tests require no source Python checkout or network access.
- Added optional CTest integration via `BUILD_TESTING=ON`; normal builds still contain one application target. Test checks remain active in Release, and failures report a source line.
- Per the user's clarification, README now retains only the bare number `6 950 000` in place of the earlier performance sentence; no throughput measurement was performed.
- Validation: exported the staged files with `git checkout-index` into a fresh ignored build directory. That snapshot configured successfully, built Debug and Release without compiler/linker warnings, and passed CTest in both variants (one registered suite, 25 checks per run). Both application executables also exited with code 0. This verifies the staged source and fixture are sufficient without the temporary harness or source Python checkout.
- Updated staging to include the current source, documentation, shared IDE settings, attributes and tests. Build output and local IDE workspace state remain ignored. No commit was created.

To reproduce the tests from the initialized compiler terminal:

```powershell
$env:CXX = "icx-cl"
cmake -S . -B build/cli -G "Ninja Multi-Config" -DBUILD_TESTING=ON
cmake --build build/cli --config Debug
ctest --test-dir build/cli -C Debug --output-on-failure --no-tests=error
cmake --build build/cli --config Release
ctest --test-dir build/cli -C Release --output-on-failure --no-tests=error
```

## Simplified URL factory tests — 2026-10-25

Replaced the earlier suite at the user's request with nine plain assertions in `test/URLFactoryTest.cpp`, covering only URLFactory. The test checks stream and snapshot URLs for all three markets, Spot depth streams, a custom snapshot limit and rejection of an empty pair list. No helpers, frameworks, logo checks or fixtures remain.

Debug and Release builds and CTest runs passed. `/UNDEBUG` follows `/DNDEBUG` in the Release test compile command, keeping assertions active. The test target uses `/WX`; both builds completed without warnings.

At that stage, the preset could reset the compiler cache on reconfiguration, dropping `BUILD_TESTING`. The later profile simplification removed that preset; the current commands above use the compiler environment for initial selection and make CTest fail if no tests are registered.

## File utilities for the sink — 2026-10-25

Added `utils/FileUtils.hpp` and `.cpp` to the application target. Only `getBaseOfBlobFileName(assetParameters)` is ported: it is the file utility called by Python's DataArchiver and SnapshotSrv. CSV, scraper, directory-browser and data-quality helpers are excluded.

The function preserves Python's enum tokens, lowercase pair and UTC timestamp format at second precision, without a file extension. It requires exactly one non-empty pair and rejects invalid enum values. It uses only the standard library and has no shared mutable state. The facade remains declaration-only; this helper does not write files.

Validation: Debug and Release application builds succeeded. A temporary check under ignored `build/`, compiled with `/W4 /WX` in both variants, verified UTC filename formatting, all three markets, all stream enum values, preservation of input data, and rejection of missing, empty or multiple pairs. No permanent test target was added.

## Pre-push review — 2026-10-25

Scanned repository source and configuration, excluding generated build trees and local IDE workspace data. C++ and CMake contain no comments; removed twelve comments from `.gitignore` and `.gitattributes` without changing their rules.

A fresh `build/prepush-check` configuration with `BUILD_TESTING=ON` built both Debug and Release without warnings. URLFactory CTest and the minimal application launch passed in each variant. This checks the working tree; it does not claim that unstaged changes are included in a commit.

Review findings: the working `.idea/cmake.xml` has only Release, while the shared run configuration selects Debug and the staged profile file still contains both variants. User changes to URLFactory and its test also differ from staging. These edits were preserved. The previously documented preset cache-reset issue remains.

## Simplified CLion profiles — 2026-10-25

Compared the reference `CPlusPlusBinanceUnfazedOrderBook` workspace: it uses only native Debug and Release profiles. This project now shares those same two profile names, both selecting Intel C++. Removed `CMakePresets.json` and the three imported preset entries from the local workspace. The shared run configuration defaults to Release. Existing build directories were retained.

README and current build instructions now use ordinary CMake commands with `CXX=icx-cl`, writing CLI output to `build/cli`. Two consecutive CLI configurations preserved `BUILD_TESTING=ON` without resetting the compiler cache. Debug/Release builds and CTest passed, and both native profile configurations built and launched successfully. No compiler/linker warnings were emitted.

Reload or reopen the project in CLion to discard its in-memory preset selection. The open IDE rewrote the selected target to the old preset during validation; the profile files contain only the two shared native configurations. GUI refresh was not exercised.

## C++ formatting configuration — 2026-10-25

Added `.clang-format` after inspecting the Python reference's URL factory, sink facade, writer, asset parameters and CSV concatenator. The Python files have no shared formatter configuration and vary in manual wrapping, so this is an adaptation, not a claim of identical formatting across languages.

The user's subsequent C++ examples define the final conventions: two-space indentation, attached opening braces for all blocks, references next to parameter names, and vertical function-definition parameters. Include order and up to two empty lines are preserved, and no hard column limit is imposed. PascalCase/camelCase remain naming rules in AGENTS.md; the formatter does not rename identifiers or add namespace comments.

The bundled clang-format 22.0.0git accepts the configuration. Formatting temporary copies of all 18 C++ files and running a second pass with `--dry-run --Werror` succeeded. Source files were not reformatted and no compilation was needed for this configuration-only change.

Known limitation: `BlockIndent` places a multiline closing `) {` at the declaration's indentation, rather than adding the two spaces shown in the user's example. This is the closest supported layout tested with the installed formatter. Function definitions force a break before parameters; short declarations and calls can retain their existing compact layout. Options reference: [ClangFormatStyleOptions](https://clang.llvm.org/docs/ClangFormatStyleOptions.html).

## CLion formatter executable fix — 2026-10-25

The local `.idea/editor.xml` selected a custom formatter executable but pointed to the repository's `.clang-format` configuration file. Corrected that executable path to CLion's bundled Windows x64 `clang-format.exe`. The executable runs, accepts the current style file and formats a header successfully. Local editor settings remain ignored by Git; source files and the user's style edits were preserved. The user also confirmed the closing `) {` aligned with the declaration.

## Architecture v0.2 implementation — 2026-10-25

Read the complete design decisions/model and the corresponding Python sink, stream, client, collector, queues, writer, archiver, snapshots, emergency sender, S3, listener and configuration modules. Implemented the FIXED-7 baseline in one process with six ingress owners and bounded downstream handoff. The user's TQ/DDQ predicate requirement explicitly supersedes the architecture's proposed replacement acceptance rules. No TQ/DDQ tests were written or executed.

The implementation includes custom RFC 6455 upgrade/frame/fragment/control handling over curl's TCP/TLS connect-only adapter; preallocated normal/large slabs; batch SPSC plus completion/recycle queues; source-compatible filters; ordered generational rotation control; explicit disconnect/overrun/deadline records; incremental JSON/ZIP64; per-window parts/manifests; shared strict spool byte reservations; SigV4 single/multipart upload, abort, retry and cancellation; REST snapshots; observer facade; CLI/configuration and graceful shutdown. Exact contracts and limits are in [IMPLEMENTATION.md](IMPLEMENTATION.md).

Dependencies are pinned by version and archive SHA-256: curl tag `curl-8_23_0` (its source reports `8.23.0-DEV`), zlib `v1.3.2`, simdjson `v5.0.5`. They build with the existing Intel toolchain. Windows TLS uses Schannel; crypto primitives use BCrypt. No external WebSocket library is used. Test-only prerequisites are Python and OpenSSL for generating a local certificate. Both CLion profiles explicitly select `icx-cl` for C and C++; the single application run configuration loads `Config.example.json`.

Validation on Windows x64 / i9-13980HX (24 physical cores, 32 logical processors), Intel oneAPI 2025.3.1, CMake 4.1.2:

- Debug and Release builds and all three CTest entries passed: URLFactoryTest, RuntimeTest, IntegrationTest. Current own-source compilation emits no warnings; test targets use warnings as errors and retain assertions in Release.
- SPSC checks cover full/empty, wraparound, caller ownership on failed put, large slab exhaustion, payload lifetime, partial final batches and 400,000 concurrently transferred variable-sized records. The consumer reads/verifies every payload byte and deliberately pauses.
- Local integration uses real WSS/TLS and tests trusted and untrusted certificates, incorrect upgrades, invalid masked/RSV/continuation/control/length/UTF-8/close frames, interleaved ping, fragmented messages and a 70,000-byte transport message.
- Six local WSS lanes each deliver 100 records, including one 300,000-byte field per lane, through actual JSON, ZIP and Backblaze-fixture runs. Output is opened with Python's independent JSON/ZIP readers; record counts, CRCs, timestamps, snapshots, part manifests and clean shutdown are checked.
- A local S3 fixture independently verifies AWS SigV4 headers and payload hashes, receives a multipart file larger than 9 MiB, verifies part assembly, injects a retryable failure, and checks abort on an error body returned with HTTP 200. This is a labelled fixture, not a real B2 account upload.
- Additional cancellation verification stalls a multipart PUT and checks termination within five seconds. The integration runner then resumes any completed spool files retained during application shutdown and verifies their remote objects/manifests. A fixture assumption that shutdown must empty the spool was corrected to this explicit recovery contract.
- Both native CLion profile commands configured, built and ran `--check-config` successfully with testing disabled, retaining one application target. All nine Python files listed in the supplied architecture source manifest still match their SHA-256 hashes. Formatting and `git diff --check` passed. No source Python file or supplied architecture artifact was edited.
- A preliminary pinned Release in-memory measurement on logical CPUs 1/2 transferred 400,000 records / 217,297,600 payload bytes in 0.164922 s: approximately 2.43M records/s and 1.32 GB/s. Sampled p50 was 57,000 ns and p99 11,095,700 ns, including deliberate consumer pauses. This measures payload copy/read/check, not descriptor-only throughput or WebSockets; no competitive baseline or fastest-queue claim is made. Reproduce with `build/cli/Release/RuntimeTest.exe --benchmark`.
- An 8-second live Binance listen-only smoke received/accepted 410 messages with zero overruns. A follow-up 20-second run confirmed all six feeds: Spot trade 1,147; USD-M trade 532; COIN-M trade 48; Spot depth 192; USD-M depth 189; COIN-M depth 174. Total 2,282 messages / 1,364,249 payload bytes; zero overruns and no worker failure. Rotation was not exercised.
- A final six-second live ZIP run accepted 164 records and flushed five ZIP files at shutdown. Independent Python ZIP/CRC/JSON reading confirmed exactly 164 archived records and no remaining `.part` files. COIN-M trade was silent during this shorter run; its live reception was established by the earlier 20-second run.

Remaining validation boundaries: no TQ/DDQ rotation tests by user request, no real authenticated B2 bucket, no Linux build/runtime (WSL is unavailable), no kernel/NIC timestamp provenance, no production soak or competitive queue benchmark. These are not presented as validated. SCALE-OUT and bypass remain the design's later measured alternatives. No 100M/s guarantee is asserted.

Build from a terminal initialized for Intel and MSVC:

```powershell
$env:CC = "icx-cl"
$env:CXX = "icx-cl"
cmake -S . -B build/cli -G "Ninja Multi-Config" -DBUILD_TESTING=ON
cmake --build build/cli --config Debug
ctest --test-dir build/cli -C Debug --output-on-failure --no-tests=error
cmake --build build/cli --config Release
ctest --test-dir build/cli -C Release --output-on-failure --no-tests=error
```

## No-argument startup and console banner ? 2026-10-26

Preserved the user's simplified `main()` and explicit configuration path. Added a signal-controlled wait so the asynchronous sink remains alive, explicit `stop()` to flush/join and propagate worker failures, and a nonzero exit on exceptions. Ctrl+C stops collection; final counters print after successful shutdown. CLion uses `bin/` as its working directory for the relative output path. No CLI options are supported.

Replaced the oversized Python banner with compact ASCII branding and wrote it to stdout so CLion does not treat the banner as error output. Python remains unchanged.

Validation: Intel Debug and Release builds passed. Separate eight-second no-argument live Binance runs received and archived 1,542 and 1,152 records respectively, across all six lanes, with zero overruns. Both handled an actual Windows console Ctrl+C event, closed their JSON files, and exited with code 0. Independent Python JSON reads counted exactly the accepted records. No rotation or cloud upload was exercised. The existing IntegrationTest runner still requires the removed CLI configuration/timed-run interface and was not run; its historical results above do not validate this entry point.

## Minimal main - 2026-10-26

At the user's request, removed signal handlers, exception handling and status output from main. It loads the same configuration, starts the sink and sleeps for one second while it is running, without a time limit. A worker-triggered stop leaves the loop and calls `stop()` to propagate failures. External process termination no longer performs the previously tested graceful Ctrl+C shutdown.

Validation: Debug and Release built successfully and each remained running during a three-second no-argument smoke check, then was forcibly terminated. This check does not validate graceful shutdown or archive completion.

## Original banner retained - 2026-10-26

The original Python ASCII banner is restored in the working tree. Retained stdout output in the sink constructor, avoiding CLion stderr coloring. Debug and Release builds passed; captured application output confirmed the complete banner on stdout in both variants. The wide banner still needs sufficient console width or a smaller monospace font.
