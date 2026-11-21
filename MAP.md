# Repository map

Binance **archival sink**, not an order-book engine or listener: combined WebSocket raw trade/depth JSON -> per-stream byte rings -> compatibility filters -> periodic per-pair JSON/ZIP -> disk or Backblaze S3. Optional REST snapshots and spool recovery run separately. Instruments are fixed at startup.

**Entry:** [bin/Main.cpp](bin/Main.cpp) `main` / `runApplication`; public [data_sink/DataSinkFacade.hpp](data_sink/DataSinkFacade.hpp) `BinanceDataSink` / `launchDataSink`. **Build:** IntelLLVM, requested C++26, CMake, Windows/Linux; application target `UnhumanBinanceDataProcessor`. Read [AGENTS.md](AGENTS.md) before changes; setup is in [README.md](README.md).

**Baseline:** `5978c0083af0b58a3a91f3ecdc88e7e5e025a1b2`, verified 2026-11-21. Inspection included pre-existing uncommitted build/startup edits, committed concurrently into this HEAD; inspected non-map file hashes remained unchanged. Final worktree has no uncommitted source edits; this map is newly untracked after the prior map's deletion. Verify against source after changes. Coverage means test scenarios exist, not that they ran for this map. No measured performance claim is established here.

## Task-to-source navigation

| Task / concern | Start here | Related sources / change impact | Important constraint |
| --- | --- | --- | --- |
| Startup, stop, worker failure | [DataSinkFacade.cpp](data_sink/DataSinkFacade.cpp): `run`, `stop`; [Main.cpp](bin/Main.cpp): `runApplication` | [Runtime.cpp](utils/Runtime.cpp): `FailureState`; all services | Producer joins precede final collector signal; failed workers may prevent complete drain. |
| Receive path, frames, latency | [WebSocket.cpp](core/WebSocket.cpp): `poll`, `parseFrames` | [Client.cpp](core/Client.cpp): `run`, `poll`; [Network.cpp](core/Network.cpp): `configureHttp`; `ClientBenchmark` | curl TCP/TLS with custom WS framing; timestamp before parse/producer mutex; callback views are borrowed. |
| Ring capacity, copies, atomics | [SRB.hpp](core/SRB.hpp), [SRB.cpp](core/SRB.cpp): `putNowait`, `getNowait`, `copyIn`, `copyOut` | [SrbPool.hpp](core/SrbPool.hpp); `Client::poll`; [QueueFeeder.cpp](core/QueueFeeder.cpp); [SrbTest.cpp](test/test/SrbTest.cpp) (inactive) | One serialized producer endpoint, one consumer; 13-byte metadata; power-of-two capacity; INV-01/02. |
| Stream rotation / reconnect | [StreamSrv.cpp](core/StreamSrv.cpp): `streamLoop` | `Client::close`; both queues' `SwitchingWsStrategy`; `didWsSwitch` | One global overlap at a time; queue authorizes cutover; no overlap deadline or drained-ring handshake. |
| Trade duplicates / switching | [TradeQueue.cpp](core/TradeQueue.cpp): `SwitchingWsStrategy::put`, `getMsgSigns` | [URLFactory.cpp](core/URLFactory.cpp): `getStreamUrl`; [TradeQueueTest.cpp](test/test/TradeQueueTest.cpp) | Exact raw-trade signature regex, consecutive signature equality; no cross-CID requirement. |
| Depth switching / ordering | [DepthQueue.cpp](core/DepthQueue.cpp): `appendMsgToCompareStruct`, `doLastTwoThrowsMatch` | [Runtime.cpp](utils/Runtime.cpp): `streamName`; [DepthQueueTest.cpp](test/test/DepthQueueTest.cpp) | Ordered window equality after textual event-time removal; not update-ID continuity validation. |
| Fairness, timestamp units | [QueueFeeder.cpp](core/QueueFeeder.cpp): `run` | `apSrbIdx` in [SRB.hpp](core/SRB.hpp); [Runtime.hpp](utils/Runtime.hpp): rounding helpers | At most 64 records per configured queue/pass; Spot us, Futures ms; one busy-poll feeder. |
| Queue memory / archive cadence | [DataCollector.cpp](core/DataCollector.cpp): `run` | [QMsg.hpp](core/QMsg.hpp); queues' `get`; [DataWriter.cpp](core/DataWriter.cpp) | Snapshot of each queue count; drains/grouping before sequential saves; no accepted-queue byte budget. |
| ZIP, local files, name collisions | [DataWriter.cpp](core/DataWriter.cpp): `ArchiveOutput`, `saveData`; [ZipWriter.cpp](core/ZipWriter.cpp) | [FileUtils.cpp](utils/FileUtils.cpp): `getBaseOfBlobFileName`; collector and snapshots | Exclusive `.part` creation, hard-link publication; second-resolution names; no crash-recovery processing of `.part`. |
| Cloud retry / recovery | [S3Client.cpp](cloud_storage_clients/S3Client.cpp): `uploadParts`; `DataWriter::sendZippedJson` | [EmergencySender.cpp](core/EmergencySender.cpp): `flushZipDirOnce`; `httpRequest` in `Network.cpp` | RAM ZIP first; five primary attempts then spool; recovery deletes only after success. |
| Snapshot schedule / schema | [SnapshotSrv.cpp](core/SnapshotSrv.cpp): `calcNextSnapshotTime`, `requestSnapshotWithTimestamps` | `URLFactory::getDifferenceDepthSnapshotUrl`; `DataWriter` | Only configured Depth markets; `_rq`/`_rc` always epoch ms; independent of stream cutover. |
| Config, CPUs, credentials | [DataSinkCfg.cpp](enums/DataSinkCfg.cpp): `fromFile`, `validate`; [sCfg.hpp](enums/sCfg.hpp) | [InstrumentMatrix.hpp](enums/InstrumentMatrix.hpp); [BlobConnParams.cpp](enums/BlobConnParams.cpp); [QueuePool.hpp](core/QueuePool.hpp) | JSON `ingressCpus` maps to C++ `cliCpus`; pools built once; see configuration below. |
| Build, tests, performance evidence | [CMakeLists.txt](CMakeLists.txt); [Tests.cmake](cmake/Tests.cmake) | [Dependencies.cmake](cmake/Dependencies.cmake); [WriteCompilerInfo.cmake](cmake/WriteCompilerInfo.cmake); [test/benchmark](test/benchmark) | CTest runs complete queue suites; runtime/integration targets unavailable; benchmarks are not end-to-end evidence. |

## System architecture

`BinanceDataSink` owns cfg, pools (`QueuePool::qLookup` variants, `SrbPool::srbs`), services, threads, flags and failure state. Each configured `(Market, StreamType)` gets one queue/ring/controller. Empty pairs or streamTypes disable a market; omitted streamTypes select Depth and Trade. `data_listener/` has no tracked implementation or build entry.

Solid arrows below carry data; dashed arrows carry control. Writer boxes represent calls on the invoking worker, not extra worker threads.

```mermaid
flowchart LR
    B[Binance WSS] --> W[Client / WebSocket per connection]
    C[StreamService controllers] -. start / join .-> W
    C -. switching strategy .-> Q[TradeQueue / DepthQueue]
    W -->|callback mutex, copied bytes| R[SRB per market / stream]
    R --> F[QueueFeeder]
    F -->|owned QMsg| Q
    Q -. didWsSwitch .-> C
    Q --> D[DataCollector]
    D --> A[DataWriter / ZipWriter]
    REST[Binance REST] --> S[SnapshotSrv]
    S --> A
    A --> L[JSON / ZIP files]
    A --> U[S3Client]
    A -->|exhausted upload retries| P[spool ZIP]
    P --> E[EmergencySender]
    E --> U
    U --> B2[Backblaze]
```

## Data flow and critical paths

1. **Ingress:** `Client::run` pins its jthread -> constructs `WebSocket` -> busy-polls `Client::poll`. `WebSocket::poll` drives curl multi connect/upgrade, flushes output, then attempts up to 32 reads into a 32 KiB stack buffer. Successful nonempty `curl_easy_recv` -> `epochNs()` -> `input.append` -> `parseFrames` -> UTF-8 validation -> data callback (also for binary opcode). Ping/pong/close remain inside WebSocket. **Client reply filtering is commented out**: data messages without `stream` also enter SRB.
2. **Publish / consume:** callback locks controller-local `srbMutex` -> `Client::putNowait` -> `SRB::putNowait` copies metadata/payload and release-publishes. False throws `BufferOverrun`. `QueueFeeder::run` copies into reusable `std::string` (resize may allocate), releases ring space, rounds timestamp -> `q.put`. Accepted records get another owned string copy in `std::deque<QMsg>`. Overlap publication follows mutex acquisition, not necessarily timestamp order.
3. **Collect / save:** sleep `fileDurationSeconds` -> snapshot each `qsize()` -> that many `getNowait()` calls -> copy front `QMsg`, append top-level `_E`, pop -> `streamName` parses with thread-local simdjson -> group JSON arrays by `(market, streamType, pair)` -> sequential saves outside queue locks. New arrivals wait for a later pass; the next interval starts after saves. No archive worker or size-based rotation.
4. **Cloud:** `saveData` -> `sendZippedJson` -> RAM ZIP -> `S3Client::uploadPayload` -> synchronous signed HTTP. At most 8 MiB uses one PUT; larger payloads use sequential 8 MiB parts (max 10,000), ETags, completion-body check and best-effort abort. Five full attempts with configured sleeps precede ZIP spool fallback. Recovery reads reusable part buffers and deletes files only after success.
5. **Snapshot:** wait for scheduled epoch second -> sequential selected-pair REST GETs -> parse `lastUpdateId` -> insert `_rq`/`_rc` -> writer. `calcNextSnapshotTime` chooses next midnight +10 s if the normal next fetch falls within the preceding minute or later. Download failures log/skip; save failures escape to facade. Snapshots neither reconcile queues nor repair gaps.

**Timestamps:** `epochNs` in [Runtime.cpp](utils/Runtime.cpp): Windows precise FILETIME -> Unix ns (100 ns representation), Linux `system_clock`. Application read time, not NIC/kernel or monotonic time. Messages completed by a read share its timestamp, including completing fragments. Feeder rounds to Spot us / Futures ms; queues append `_E`, leaving exchange `E` intact. URLFactory requests Spot `timeUnit=microsecond`. Steady clock drives deadlines/rotations/sleeps. No cross-stream total ordering.

## Concurrency, ownership and synchronization

One process; `N` configured streams (up to six), normally `N` receive jthreads + `N` controllers + supervisor/facade workers. One rotation can add a receive jthread under global `overlapLock`; this is not a fixed seven-thread topology.

| Execution context | Owned / borrowed state | Communication and lifetime |
| --- | --- | --- |
| Main / facade caller | Owns sink; signal handler sets `volatile sig_atomic_t stopRequested` | Main polls at 100 ms and calls `stop`; facade `lifecycle` mutex serializes run/stop. Signal variable is not worker synchronization. |
| StreamService supervisor `t3` + one `streamLoop` per queue | Controllers own old/new Clients and local producer mutex; borrow stable pools | Global `overlapLock` serializes rotations; direct queue strategy setters lock queue mutex; atomic `didWsSwitch` acknowledges predicate match. |
| Client receive jthread | Owns WS/curl handles and frame strings; borrows SRB and controller mutex | All ring puts under shared per-ring mutex. `open` atomic informs controller; `FailureState` carries exceptions. Join before closing/resetting WS or destroying mutex. |
| QueueFeeder `t2` | Sole ring consumer; reusable copied message | Busy-polls; invokes locked queue puts; exits only after every ring is producer-done and empty. No independent stop flag. |
| DataCollector `t1` | Owns local DataWriter, grouped arrays, filename history; borrows cfg/pool/final-stop flag | Sole production queue consumer; each operation locks queue mutex. Blocking compression, disk and primary uploads run here. |
| SnapshotSrv `t4` (optional) | Own cfg copy and per-fetch writer; borrows shared stop flag | Blocking GET supports cancellation; writer uploads do not receive the stop flag. |
| EmergencySender `t5` (Backblaze only) | Own DataWriter; borrows shared stop flag | Scans completed `.zip` after each retry interval; recovery HTTP observes stop flag. No immediate startup flush. |

**Affinity:** `pinThread` calls `SetThreadAffinityMask` / `pthread_setaffinity_np`, throwing on failure. Facade caller and all non-receive workers use `downstreamCpu`; receivers use `cliCpus[apSrbIdx(...)]` (same CPU for overlapping clients). Index order: Spot/USD-M/COIN-M trades, then depth. Both checked-in JSONs specify downstream `10`, ingress `[14,0,12,6,2,4]`: configuration, not verified physical-core/SMT topology. No wired NUMA allocation or CPU-isolation setup.

## Architectural invariants and modification risks

| ID / scope | Contract supported by implementation | Inspect together before changing |
| --- | --- | --- |
| **INV-01: SRB publication** | Serialized producers only; one consumer. Producer copies bytes before `write.store(release)`; consumer `write.load(acquire)` observes published bytes. Consumer completes copy before `read.store(release)`; producer `read.load(acquire)` gates reuse. Relaxed own-position loads rely on that ownership; overlapping producers also require mutex handoff. | `SRB`, `Client::poll`, `StreamService::streamLoop`, `QueueFeeder`. Lock-free `size_t` atomics are statically asserted; the whole pipeline is not lock-free. |
| **INV-02: SRB format / bounds** | Native-endian copied metadata: uint8 CID + uint64 epoch ns + uint32 length = 13 bytes, then payload. No struct overlay/alignment requirement. Power-of-two capacity 16 bytes through 4 GiB on intended 64-bit build; unsigned monotonic positions and `pos & mask` locate split memcpy regions. | Capacity checks, size arithmetic, length cast, wraparound and consumer allocation must remain consistent. API assumes valid string_view and nonoverflowing `metaSize + size`; close only publishes producerDone, does not prevent further puts. |
| **INV-03: lifetime** | WS callback views refer to `input`/`fragments` and must be copied synchronously. Ring space is released only after copying into feeder storage. Queue owns accepted string; no ring pointer survives consume. | Moving parsing/copying across callbacks or changing reclamation affects all downstream consumers. |
| **INV-04: queue strategy** | Queue operations/setters use one mutex; `put` keeps a local shared_ptr to the executing strategy because it may replace itself. CID flips and strategy replacement precede `didWsSwitch.store(release)`; controller consumes via `exchange(false, acq_rel)`. | `TradeQueue`, `DepthQueue`, `StreamSrv`; atomic notification does not make public queue fields/deques safe for unsynchronized external access. |
| **INV-05: cutover semantics** | Current accepted CID's message is enqueued before comparison; matching incoming message triggers CID flip for subsequent puts. Trade uses consecutive signatures; depth uses ordered normalized windows. | Preserve predicates and test fixtures; neither predicate proves uninterrupted exchange history. Boolean CID reuse and backlog need separate verification. |
| **INV-06: healthy shutdown** | `stopFlag` stops producers; StreamService joins clients before ring close. Feeder drains rings, then facade sets separate `collectorStopFlag` for final queue drain. Pools outlive workers. | `DataSinkFacade::stop` joins t3, t4, t2, signals collector, then joins t1/t5. Moving final signal earlier can strand data; worker exceptions invalidate full-drain expectations. |
| **INV-07: persistence boundary** | Queue admission is RAM acceptance. Local finish flushes/closes `.part`, creates final hard link, removes `.part`; exclusive creation rejects collisions. Primary cloud fallback is only after five failed attempts. | `ArchiveOutput`, `DataCollector`, `FileUtils`, `EmergencySender`, S3 completion. No fsync-based crash-durability guarantee or `.part` recovery is implemented. |

Pools are built before workers; borrowed references assume no runtime mutation. Each queue class caps registered instances at three; `clearInstances` resets even with live objects. `TradeQueue::updatePairsN` is a no-op; Depth's version changes existing switching-window limits, not `pairsAmount`. Neither implements running subscriptions.

## Rotation, recovery and exceptional paths

```mermaid
stateDiagram-v2
    [*] --> Single: create client with cid=false
    Single --> Single: ordinary connection error / join and retry same CID
    Single --> Overlap: lifetime elapsed + open + overlapLock acquired
    Overlap --> Single: didWsSwitch / join old, promote new, unlock
    Single --> Stopping: stop flag or fatal error
    Overlap --> Stopping: stop flag or any connection failure
    Stopping --> [*]: join clients, close ring
```

- **Controller:** initial deadline starts after launching Client, not after handshake. Sleep: normal 10 s, overlap 10 ms. Ordinary non-overlap errors retry after interruptible 1 s, preserving CID/queue state. `BufferOverrun`, `invalid_argument`, or connection failure while owning overlapLock are fatal. No overlap-match timeout: quiet/unmatched streams can indefinitely block other rotations.
- **Trade:** `getMsgSigns` matches adjacent compact `"s":"...","t":digits`. Equality with `lastMsgSigns` triggers cutover without requiring different CIDs. Signature persists across strategy changes; continuous mode does not update it. Compatibility tests are not a continuity proof.
- **Depth:** `delEventTs` removes exact `"E":digits,` text. Each CID retains `pairsAmount` normalized messages. Both windows must be full, contain that many unique `stream` names each, and have equal ordered strings. No arbitrary-JSON canonicalization or update-ID gap tracking; ordering/formatting differences can prevent cutover.
- **Generations:** strategy change is direct, not ordered behind SRB records. Promotion joins old Client but does not drain the ring before later boolean-CID reuse. Separation under backlog is unverified.
- **Failure:** `FailureState::capture` retains first exception under mutex; worker guards signal shared stop; Main stops/returns 1. Client failures surface on controller polls. Synchronous stop can wait for normal 10 s sleep and uncancelled primary uploads. Failed feeder/collector cannot promise saved backlog. `run` is one-shot (`started` stays true).
- **WebSocket:** `Connecting -> Handshake -> Open -> Closing -> Closed`; `poll` checks connect/handshake and 2 s close deadlines, finishes close after output flush. `Client::close` joins, calls WS close, then resets without further polling; no peer acknowledgment is established.

## Performance-critical implementation index

Priority is investigation value, not measured bottleneck rank.

| Component / source | Mechanism worth preserving or measuring | Verification / limits |
| --- | --- | --- |
| `SRB::putNowait` / [SRB.cpp](core/SRB.cpp) | Preallocated zero-initialized byte array, split memcpy, mask indexing, 64-byte-aligned read/write atomics. Method itself contains no allocation, clock, parsing, locks or waits; caller locks. Runtime is payload-size dependent. | `SrbBenchmark` isolates puts; stronger allocation/concurrency checks in inactive `SrbTest.cpp`. No wait-free claim or measured cache-line benefit. |
| `WebSocket::poll` / [WebSocket.cpp](core/WebSocket.cpp) | 32-read batch bound; clock per successful read; string append/erase, fragment buffering, UTF-8 scan and callback dispatch before ring copy. No implemented data-frame or aggregate-fragment byte cap. | `ClientBenchmark` exercises loopback framing but excludes TLS, concurrent consume and archival. Profile copying and polling as well as ring puts. |
| Queue strategies / [TradeQueue.cpp](core/TradeQueue.cpp), [DepthQueue.cpp](core/DepthQueue.cpp) | Mutex, virtual dispatch and shared_ptr lifetime; string/deque allocation; overlap adds regex and (depth) repeated simdjson parsing plus string sets/window equality. `get` copies and formats while locked. | Full queue suites; depth comparison timing case. Public state bypasses synchronization if external callers use it directly. |
| Feeder / [QueueFeeder.cpp](core/QueueFeeder.cpp) | Shared consumer CPU across streams; 64-record quota counts records, not bytes. Busy scan plus queue contention; large records can change fairness and ring occupancy. | No active end-to-end multi-stream/backpressure test. |
| Collector / [DataCollector.cpp](core/DataCollector.cpp) | Unbounded accepted deques and per-pair array strings; full arrays coexist with RAM ZIP payload during upload. One slow save delays all streams' next collection. | No active persistence/integration coverage; bounded SRB does not bound process memory. |
| ZIP / [ZipWriter.cpp](core/ZipWriter.cpp) | DEFLATE level 9, 1 MiB input chunks, 32 KiB output buffer, CRC, explicit little-endian ZIP64 structures. Output callback consumes borrowed buffer synchronously. | No active ZIP interoperability/crash test. Any compression change affects RAM, collector cadence and cloud payload. |
| Build / [CMakeLists.txt](CMakeLists.txt) | Release host-ISA optimization, precise FP, automatic streaming stores disabled. | Configured options are not throughput evidence; host-targeted binaries require compatible execution CPUs. No project manual SIMD/unrolling/prefetch path was found in the active sources. |

## Configuration and external boundaries

[DataSinkCfg::fromFile](enums/DataSinkCfg.cpp) requires `sCfg` with `srbCapacityBytes`, `connTimeOutS`, `uploadRetryIntervalS`, `emergencyRetryIntervalS`, `downstreamCpu`, six `ingressCpus`; programmatic callers must initialize these too. `validate` lowercases pairs, rejects invalid/duplicate names or >1024 pairs/active market, checks times/capacity and creates output directory. Facade constructs pools before its own validation; CLI validates first.

Config path / `savePath` resolve from cwd; `sourcePath` is absolute display metadata. Relative `blobConnParamsEnv` resolves from JSON directory. BlobConnParams owns credential parsing: explicit JSON endpoint/bucket > file > environment filling absent fields (not present-but-empty values). URLFactory owns raw `@trade` / `@depth@100ms` URLs and uppercases only a local REST pair copy.

[Dependencies.cmake](cmake/Dependencies.cmake) hash-pins curl 8.23.0, zlib 1.3.2, simdjson 5.0.5 (FetchContent/build artifacts). curl WebSockets are disabled; custom framing uses `CONNECT_ONLY` TCP/TLS. TLS: Schannel/Windows, OpenSSL/Linux; crypto: BCrypt/Windows, OpenSSL/Linux. `configureHttp` enables peer/host verification and TCP_NODELAY. `httpRequest` blocks in curl, caps response body at 32 MiB, supports optional stop callback and rejects non-2xx. No application deployment orchestration.

## Build and verification

[README.md](README.md#build): build commands. `BUILD_TESTING` defaults OFF. Enforced IntelLLVM Debug/Release flags: Windows `/Od /Zi` or `/O3 /QxHost`, both `/fp:precise /Qopt-streaming-stores:never`; Linux `-O0 -g` or `-O3 -xHost`, both `-fp-model=precise -qopt-streaming-stores=never`. Regression tests enable warnings-as-errors and undefine `NDEBUG`. Standalone benchmarks use the application's shared options directly, retaining `NDEBUG` in Release and assertions in Debug. Generated `CompilerInfo.hpp` embeds the matching Main.cpp command from `compile_commands.json`; startup also prints compiler macros. This excludes other units, linker and environment-injected options.

| Target / evidence | Source and actual scope |
| --- | --- |
| `URLFactoryTest` | [URLFactoryTest.cpp](test/test/URLFactoryTest.cpp): market URLs, raw trade/depth suffixes, Spot unit query, REST case conversion without input mutation, invalid cases. |
| `TradeQueueTest`, `DepthQueueTest` | [TradeQueueTest.cpp](test/test/TradeQueueTest.cpp), [DepthQueueTest.cpp](test/test/DepthQueueTest.cpp), [QueueTestSupport.hpp](test/test/QueueTestSupport.hpp): 17 trade / 26 depth compatibility cases, including queue state, timestamps and switching sequences. No-argument execution runs all cases; optional exact name selects one. |
| CTest queue suites | [Tests.cmake](cmake/Tests.cmake) registers `TradeQueueTest` and `DepthQueueTest` without arguments, running all 17 / 26 cases in their C++ execution order. Depth `test_comparison_algorithm_benchmark` times six puts over 1,000 runs; narrow comparison timing, not transport throughput. |
| `SrbManualTest` / CTest `srbManualTest` | [srbManualTest.cpp](test/test/srbManualTest.cpp): enqueue five synthetic trades, close then drain; prints payloads and checks count/empty. Not a concurrent or comprehensive byte-integrity test. |
| `SrbBenchmark` / CTest `srbBenchmark` | [SrbBenchmark.cpp](test/benchmark/SrbBenchmark.cpp): prints its CMake compiler command; 16 MiB ring, 10,000 puts per timed batch using 100 repeated hardcoded trades; 1,000 warmups, 10,000 samples. Consumer drains outside timing; put return values ignored. Reports batch min/median/p99/mean and those times divided by 10,000, not individual put latency. |
| `ClientBenchmark` | [ClientBenchmark.cpp](test/benchmark/ClientBenchmark.cpp): prints its CMake compiler command; loopback plaintext TCP -> actual WS/Client -> ring. 100k warmup, 10m prepared unique 224-byte payloads, three runs; 4 GiB ring plus frames (~6.2 GiB). CPU mapping hardcoded. Reports min/median/max/mean delivery times and those times divided by message count. Measures delivery after handshake, before post-run integrity/order drain; excludes TLS, queue filters, concurrent consumer and persistence. |
| **Inactive** `SrbTest.cpp` | [SrbTest.cpp](test/test/SrbTest.cpp): `checkRing`, `checkPutAllocations`, `checkConcurrentChannel`; source includes wrap/full/empty, lifetime copy, large payload, pending-close, allocation counters and 400k-record producer/consumer checks with pauses. No active target calls these functions. |
| **Unavailable** runtime/integration | Runtime/collector/Python integration sources and `core/ArchiveSegmentStore.cpp` are absent; [Tests.cmake](cmake/Tests.cmake) contains no targets for them. |

After configuring with `-DBUILD_TESTING=ON` and building selected targets, the existing offline CTest selection is:

```text
ctest --test-dir build/cli -C Debug -R "^(URLFactoryTest|TradeQueueTest|DepthQueueTest|srbManualTest)$" --output-on-failure --no-tests=error
```

Use `-C Release` for the other profile. Unfiltered CTest includes expensive benchmarks. [scripts/BuildLinux.sh](scripts/BuildLinux.sh) selects Linux x86_64 Intel tooling, builds serially, runs CTest excluding both standalone benchmarks and checks runtime libraries. `.run/` provides application/benchmark Release configurations and a TradeQueue Debug configuration.

No reproducible current end-to-end report was found in tracked files; README's numeric figure lacks measurement attribution. [Architecture proposal](binance_architecture_v0_2/README.md), [DECISIONS.md](binance_architecture_v0_2/DECISIONS.md), [verification.json](binance_architecture_v0_2/verification.json): proposals/calculations/document checks, not achieved C++ throughput. FIXED-7, slabs/descriptors/reclaim and scale-out are not implemented here; its Linux inspection script is background tooling.

## Known uncertainties and documentation boundaries

1. **Documentation disagreement:** AGENTS/historical map describe Client reply handling; implementation comments it out. Non-stream JSON can fail in `streamName`/switching predicates. Inspect before asserting server-driven reconnect behavior.
2. **Cutover evidence:** no active integrated test establishes CID generation safety, quiet-symbol progress or loss/duplicate guarantees. Investigate `streamLoop`, both strategies and ring backlog together.
3. **Persistence evidence:** worker failure, blocked primary uploads, partial files and complete cloud persistence lack active integration coverage. Start with facade guards, `ArchiveOutput::finish`, S3 completion/abort.
4. **Performance attribution:** no current contention/allocator/TLS/topology/end-to-end profile establishes a bottleneck. Source mechanisms and isolated benchmarks do not prove production capacity or replace a memory-model audit after changes.
