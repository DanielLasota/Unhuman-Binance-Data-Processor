# Repository map

Binance **archival sink**, not an order-book engine or listener: combined WebSocket raw trade/depth JSON -> per-stream byte rings -> compatibility filters -> periodic per-pair JSON/ZIP -> disk or Backblaze S3. Optional REST snapshots and spool recovery run separately. Instruments are fixed at startup.

**Entry:** [bin/Main.cpp](bin/Main.cpp) `main` / `runApplication`; public [data_sink/DataSinkFacade.hpp](data_sink/DataSinkFacade.hpp) `BinanceDataSink` / `launchDataSink`. **Build:** IntelLLVM, requested C++26, CMake, Windows/Linux; application target `UnhumanBinanceDataProcessor`. Read [AGENTS.md](AGENTS.md) before changes; setup is in [README.md](README.md).

**Scope:** current source responsibilities and runtime contracts. Verify against code after changes. Listed tests describe their coverage, not a proof of live rotation, persistence or production performance.

## Task-to-source navigation

| Task / concern | Start here | Related sources / change impact | Important constraint |
| --- | --- | --- | --- |
| Startup, stop, worker failure | [DataSinkFacade.cpp](data_sink/DataSinkFacade.cpp): `run`, `stop`; [Main.cpp](bin/Main.cpp): `runApplication` | [Runtime.cpp](utils/Runtime.cpp): `FailureState`; all services | Producer joins precede final collector signal; failed workers may prevent complete drain. |
| Receive path, frames, latency | [Ws.cpp](core/Ws.cpp): `poll`, `parseFrames` | [Client.cpp](core/Client.cpp): `run`, `poll`; [Network.cpp](core/Network.cpp): `configureHttp`; `ClientBenchmark` | curl TCP/TLS with custom WS framing; Windows sockets request a 2 MiB receive buffer before connect; Linux WebSockets use ENA hardware RX timestamps via [WsTimestamp.h](core/WsTimestamp.h). Both paths timestamp before parsing and publication; callback views are borrowed. |
| Ring capacity, copies, atomics | [SRB.hpp](core/SRB.hpp), [SRB.cpp](core/SRB.cpp): `putNowait`, `getNowait`, `copyIn`, `copyOut` | [SrbPool.hpp](core/SrbPool.hpp); `Client::poll`; [QFeeder.cpp](core/QFeeder.cpp); [SrbTest.cpp](test/test/SrbTest.cpp) | Two SPSC rings per configured stream; 12-byte metadata; fixed 1 MiB capacity; INV-01/02. |
| Stream rotation / reconnect | [StreamSrv.cpp](core/StreamSrv.cpp): `streamLoop` | `Client::close`; both queues' `SwitchingWsStrategy`; `didWsSwitch` | One global overlap at a time; queue authorizes cutover; no overlap deadline or drained-ring handshake. |
| Trade duplicates / switching | [TradeQueue.cpp](core/TradeQueue.cpp): `SwitchingWsStrategy::put`, `getMsgSigns` | [URLFactory.cpp](core/URLFactory.cpp): `getStreamUrl`; [TradeQueueTest.cpp](test/test/TradeQueueTest.cpp) | Exact raw-trade signature regex, consecutive signature equality; no cross-CID requirement. |
| Depth switching / ordering | [DepthQueue.cpp](core/DepthQueue.cpp): `appendMsgToCompareStruct`, `doLastTwoThrowsMatch` | [Runtime.cpp](utils/Runtime.cpp): `streamName`; [DepthQueueTest.cpp](test/test/DepthQueueTest.cpp) | Ordered window equality after textual event-time removal; not update-ID continuity validation. |
| Fairness, timestamp units | [QFeeder.cpp](core/QFeeder.cpp): `run` | [SrbPool.hpp](core/SrbPool.hpp); [Runtime.hpp](utils/Runtime.hpp): rounding helpers | 16 attempts per ring, at most 32 records per configured queue/pass; Spot us, Futures ms; one busy-poll feeder. |
| Queue memory / archive cadence | [DataCollector.cpp](core/DataCollector.cpp): `run` | [QMsg.hpp](core/QMsg.hpp); queues' `get`; [DataWriter.cpp](core/DataWriter.cpp) | Snapshot of each queue count; drains/grouping before sequential saves; no accepted-queue byte budget. |
| ZIP, local files, name collisions | [DataWriter.cpp](core/DataWriter.cpp): `ArchiveOutput`, `saveData`; [ZipWriter.cpp](core/ZipWriter.cpp) | [FileUtils.cpp](utils/FileUtils.cpp): `getBaseOfBlobFileName`; collector and snapshots | Exclusive `.part` creation, hard-link publication; second-resolution names; no crash-recovery processing of `.part`. |
| Cloud retry / recovery | [S3Client.cpp](cloud_storage_clients/S3Client.cpp): `uploadParts`; `DataWriter::sendZippedJson` | [EmergencySender.cpp](core/EmergencySender.cpp): `flushZipDirOnce`; `httpRequest` in `Network.cpp` | RAM ZIP first; five primary attempts then spool; recovery deletes only after success. |
| Snapshot schedule / schema | [SnapshotSrv.cpp](core/SnapshotSrv.cpp): `calcNextSnapshotTime`, `requestSnapshotWithTimestamps` | `URLFactory::getDifferenceDepthSnapshotUrl`; `DataWriter` | Only configured Depth markets; `_rq`/`_rc` always epoch ms; independent of stream cutover. |
| Config, CPUs, credentials | [DataSinkCfg.cpp](enums/DataSinkCfg.cpp): `fromFile`, `validate`; [sCfg.hpp](enums/sCfg.hpp) | [InstrumentMatrix.hpp](enums/InstrumentMatrix.hpp); [BlobConnParams.cpp](enums/BlobConnParams.cpp); [QPool.hpp](core/QPool.hpp) | JSON `ingressCpus` maps to C++ `cliCpus`; pools built once; see configuration below. |
| Build, tests, performance evidence | [CMakeLists.txt](CMakeLists.txt); [Tests.cmake](cmake/Tests.cmake) | [Dependencies.cmake](cmake/Dependencies.cmake); [WriteCompilerInfo.cmake](cmake/WriteCompilerInfo.cmake); [test/benchmark](test/benchmark) | CTest runs complete queue suites; runtime/integration targets unavailable; EndToEndBenchmark covers loopback WSS through concurrent SRB consumption. |

## System architecture

`BinanceDataSink` owns cfg, pools (`QPool::qLookup` variants, `SrbPool::srbPool`), services, threads, flags and failure state. Each configured `(Market, StreamType)` gets one queue/controller and two preallocated rings, A for CID=false and B for CID=true. Each ring holds 1 MiB, for 2 MiB per configured market/stream. Ring positions are never reset between clients; reconnect preserves CID and producer ownership transfers only after join. Empty pairs or streamTypes disable a market; omitted streamTypes select Depth and Trade. `data_listener/` has no tracked implementation or build entry.

Solid arrows below carry data; dashed arrows carry control. Writer boxes represent calls on the invoking worker, not extra worker threads.

```mermaid
flowchart LR
    B[Binance WSS] --> W[Client / Ws per connection]
    C[StreamSrv controllers] -. start / join .-> W
    C -. switching strategy .-> Q[TradeQueue / DepthQueue]
    W -->|copied bytes, one producer per ring| R[SRB A and B per market / stream]
    R --> F[QFeeder]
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

1. **Ingress:** `Client::run` pins its jthread -> constructs `Ws` -> busy-polls `Client::poll`. Windows WebSocket sockets request `SO_RCVBUF=2 MiB` through the libcurl socket-option callback before connect; setup failures are explicit. Linux enables `SO_TIMESTAMPING_NEW` before connect, retains OS receive-buffer tuning and disables OpenSSL read-ahead for WebSocket handles via `CURLOPT_SSL_CTX_FUNCTION`. This kernel buffer is separate from the application SRBs. `Ws::poll` drives curl multi connect/upgrade, flushes output, then attempts up to 32 reads into a 32 KiB stack buffer. Successful nonempty `curl_easy_recv` -> select receive timestamp -> `input.append` -> `parseFrames` -> data callback with the original payload bytes for text and binary messages. `Ws` handles ping/pong/close internally and skips UTF-8 validation for data messages and close reasons. **Client reply filtering is commented out**: data messages without `stream` also enter SRB.
2. **Publish / consume:** callback -> `Client::putNowait` -> its CID-specific `SRB::putNowait`, with no producer mutex. The inline contiguous path copies metadata/payload and release-publishes; wrapped records use an out-of-line fallback. A producer-owned cached read position avoids acquiring the consumer index until cached space is insufficient; a fresh acquire precedes rejection or reuse beyond that boundary. False throws `BufferOverrun`. `QFeeder::run` performs 16 iterations per configured queue per pass, attempting one read from srb0, then one from srb1 in each iteration. It consumes at most 32 records total, or 16 from a single available ring. An empty peer does not block consumption; empty reads still count as attempts. Receive timestamps do not affect ring selection, and no next-ring preference is retained across passes. It copies into a reusable `std::string`, releases ring space, rounds timestamp -> `q.put`. Queue CID comes from the selected ring (srb0=false, srb1=true); SRB records and put/get calls carry only timestamp and payload. No ring view survives the iteration. Each ring remains FIFO even if timestamps regress. Inter-ring order follows availability and fixed srb0/srb1 attempts; there is no timestamp alignment or cutover guarantee. Accepted records get another owned string copy in `std::deque<QMsg>`.
3. **Collect / save:** sleep `fileDurationSeconds` -> snapshot each `qsize()` -> that many `getNowait()` calls -> copy front `QMsg`, append top-level `_E`, pop -> `streamName` parses with thread-local simdjson -> group JSON arrays by `(market, streamType, pair)` -> sequential saves outside queue locks. New arrivals wait for a later pass; the next interval starts after saves. No archive worker or size-based rotation.
4. **Cloud:** `saveData` -> `sendZippedJson` -> RAM ZIP -> `S3Client::uploadPayload` -> synchronous signed HTTP. At most 8 MiB uses one PUT; larger payloads use sequential 8 MiB parts (max 10,000), ETags, completion-body check and best-effort abort. Five full attempts with configured sleeps precede ZIP spool fallback. Recovery reads reusable part buffers and deletes files only after success.
5. **Snapshot:** wait for scheduled epoch second -> sequential selected-pair REST GETs -> parse `lastUpdateId` -> insert `_rq`/`_rc` -> writer. `calcNextSnapshotTime` chooses next midnight +10 s if the normal next fetch falls within the preceding minute or later. Download failures log/skip; save failures escape to facade. Snapshots neither reconcile queues nor repair gaps.

**Timestamps:** On Linux, [WsTimestamp.h](core/WsTimestamp.h) requests `SOF_TIMESTAMPING_RX_HARDWARE | SOF_TIMESTAMPING_RAW_HARDWARE` with `SO_TIMESTAMPING_NEW` and reads `scm_timestamping64.ts[2]` from `recvmsg` below TLS. The deployment requires ENA hardware RX enabled and Amazon Time Sync UTC timestamps. Only loopback fixture hosts (`127.0.0.1`, `localhost`, `[::1]`) explicitly select software RX and `ts[0]` before connect. There is no runtime fallback. Each `Ws` owns the Unix ns timestamp from its most recent nonempty TCP read. Empty reads and retries preserve it. Missing, truncated or invalid control data on any nonempty read sets a persistent error so a later valid read cannot hide it. `WsTimestampError` stops the stream before publishing affected payloads and propagates through the controller to stop the sink. Windows samples `epochNs()` after a successful nonempty `curl_easy_recv` using precise FILETIME (100 ns representation). Messages completed by a plaintext read share its timestamp, including completing fragments. Disabling TLS read-ahead limits reads across records. TCP coalescing and multiple messages in a TLS record can still produce identical timestamps. Feeder rounds to Spot us / Futures ms and queues append `_E`, leaving exchange `E` intact. URLFactory requests Spot `timeUnit=microsecond`. Steady clock drives deadlines/rotations/sleeps. No cross-stream total ordering.

[Dependencies.cmake](cmake/Dependencies.cmake) force-includes the Linux hook only in the pinned curl `lib/cf-socket.c`. Its `sread` uses the easy handle’s socket callback and context to select timestamped WebSocket reads. Other transfers retain `recv`. The aligned control buffer holds exactly one `scm_timestamping64` message. Enabling additional ancillary data requires revisiting this bound and parsing all headers. Recheck both `sread` call sites and the OpenSSL connection filter when upgrading curl.

## Concurrency, ownership and synchronization

One process; `N` configured streams (up to six), normally `N` receive jthreads + `N` controllers + supervisor/facade workers. One rotation can add a receive jthread under global `overlapLock`; this is not a fixed seven-thread topology.

| Execution context | Owned / borrowed state | Communication and lifetime |
| --- | --- | --- |
| Main / facade caller | Owns sink; signal handler sets `volatile sig_atomic_t stopRequested` | Main polls at 100 ms and calls `stop`; facade `lifecycle` mutex serializes run/stop. Signal variable is not worker synchronization. |
| StreamSrv supervisor `t3` + one `streamLoop` per queue | Controllers own old/new Clients; borrow stable pools with A/B rings | Global `overlapLock` serializes rotations; direct queue strategy setters lock queue mutex; atomic `didWsSwitch` acknowledges predicate match. |
| Client receive jthread | Owns WS/curl handles and frame strings; borrows its CID-specific SRB | One producer per ring; no callback mutex. `open` atomic informs controller; `FailureState` carries exceptions. Join before closing/resetting WS or transferring the same ring to another producer. |
| QFeeder `t2` | Sole ring consumer; reusable copied message | Busy-polls; invokes locked queue puts; exits only after every ring is producer-done and empty. No independent stop flag. |
| DataCollector `t1` | Owns local DataWriter, grouped arrays, filename history; borrows cfg/pool/final-stop flag | Sole production queue consumer; each operation locks queue mutex. Blocking compression, disk and primary uploads run here. |
| SnapshotSrv `t4` (optional) | Own cfg copy and per-fetch writer; borrows shared stop flag | Blocking GET supports cancellation; writer uploads do not receive the stop flag. |
| EmergencySender `t5` (Backblaze only) | Own DataWriter; borrows shared stop flag | Scans completed `.zip` after each retry interval; recovery HTTP observes stop flag. No immediate startup flush. |

**Affinity:** `pinThread` calls `SetThreadAffinityMask` / `pthread_setaffinity_np`, throwing on failure. Facade caller and all non-receive workers use `downstreamCpu`; receivers use `cliCpus[apSrbIdx(...)]` (same CPU for overlapping clients). Index order: Spot/USD-M/COIN-M trades, then depth. Both checked-in JSONs specify downstream `10`, ingress `[14,0,12,6,2,4]`: configuration, not verified physical-core/SMT topology. No wired NUMA allocation or CPU-isolation setup.

## Architectural invariants and modification risks

| ID / scope | Contract supported by implementation | Inspect together before changing |
| --- | --- | --- |
| **INV-01: SRB publication** | One producer and one consumer per ring. Producer copies bytes before `write.store(release)`; consumer `write.load(acquire)` observes published bytes. Consumer completes copy before `read.store(release)`; producer acquires `read` when its cached free space is insufficient. The cached boundary can only conservatively underestimate available space. Producer-only cache handoff is ordered by old-thread join and new-thread start. `peekTimestamp` is consumer-only and does not release ring space. | `SRB`, `Client::poll`, `StreamSrv::streamLoop`, `QFeeder`. Lock-free `size_t` atomics are statically asserted; the whole pipeline is not lock-free. |
| **INV-02: SRB format / bounds** | Native-endian copied metadata: uint64 epoch ns + uint32 length = 12 bytes, then payload. No struct overlay/alignment requirement. Fixed 1 MiB capacity with a compile-time mask; unsigned monotonic positions and `pos & mask` locate split memcpy regions. | Capacity checks, size arithmetic, length cast, wraparound and consumer allocation must remain consistent. API assumes valid string_view; payload length is checked before adding metadata; close only publishes producerDone, does not prevent further puts. |
| **INV-03: lifetime** | WS callback views refer to `input`/`fragments` and must be copied synchronously. Ring space is released only after copying into feeder storage. Queue owns accepted string; no ring pointer survives consume. | Moving parsing/copying across callbacks or changing reclamation affects all downstream consumers. |
| **INV-04: queue strategy** | Queue operations/setters use one mutex; `put` keeps a local shared_ptr to the executing strategy because it may replace itself. CID flips and strategy replacement precede `didWsSwitch.store(release)`; controller consumes via `exchange(false, acq_rel)`. | `TradeQueue`, `DepthQueue`, `StreamSrv`; atomic notification does not make public queue fields/deques safe for unsynchronized external access. |
| **INV-05: cutover semantics** | Current accepted CID's message is enqueued before comparison; matching incoming message triggers CID flip for subsequent puts. Trade uses consecutive signatures; depth uses ordered normalized windows. | Preserve predicates and test fixtures; neither predicate proves uninterrupted exchange history. Boolean CID reuse and backlog need separate verification. |
| **INV-06: healthy shutdown** | `stopFlag` stops producers; StreamSrv joins both clients before closing both rings. Feeder drains rings, then facade sets separate `collectorStopFlag` for final queue drain. Pools outlive workers. | `DataSinkFacade::stop` joins t3, t4, t2, signals collector, then joins t1/t5. Moving final signal earlier can strand data; worker exceptions invalidate full-drain expectations. |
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

- **Controller:** initial deadline starts after launching Client, not after handshake. Sleep: normal 10 s, overlap 10 ms. Ordinary non-overlap errors retry after interruptible 1 s, preserving CID/queue state. `BufferOverrun`, `WsTimestampError`, `invalid_argument`, or connection failure while owning overlapLock are fatal. No overlap-match timeout: quiet/unmatched streams can indefinitely block other rotations.
- **Trade:** `getMsgSigns` matches adjacent compact `"s":"...","t":digits`. Equality with `lastMsgSigns` triggers cutover without requiring different CIDs. Signature persists across strategy changes; continuous mode does not update it. Compatibility tests are not a continuity proof.
- **Depth:** `delEventTs` removes exact `"E":digits,` text. Each CID retains `pairsAmount` normalized messages. Both windows must be full, contain that many unique `stream` names each, and have equal ordered strings. No arbitrary-JSON canonicalization or update-ID gap tracking; ordering/formatting differences can prevent cutover.
- **Generations:** strategy change is direct, not ordered behind SRB records. Promotion joins old Client but does not drain its ring before later boolean-CID reuse. Both rings retain monotonic positions and producer caches across reconnect and reuse. Separation under backlog is unverified.
- **Failure:** `FailureState::capture` retains first exception under mutex; worker guards signal shared stop; Main stops/returns 1. Client failures surface on controller polls. Synchronous stop can wait for normal 10 s sleep and uncancelled primary uploads. Failed feeder/collector cannot promise saved backlog. `run` is one-shot (`started` stays true).
- **Ws:** `Connecting -> Handshake -> Open -> Closing -> Closed`; `poll` checks connect/handshake and 2 s close deadlines, finishes close after output flush. `Client::close` joins, calls WS close, then resets without further polling; no peer acknowledgment is established.

## Performance-critical implementation index

Priority is investigation value, not measured bottleneck rank.

| Component / source | Mechanism worth preserving or measuring | Verification / limits |
| --- | --- | --- |
| `SRB::putNowait` / [SRB.hpp](core/SRB.hpp) | Preallocated zero-initialized byte array; inline contiguous metadata/payload copies; wrapped-record fallback; mask indexing; producer-owned cached consumer position; 64-byte-aligned read/write atomics. No allocation, clock, parsing, locks or waits in the method or producer callback. Runtime is payload-size dependent. | `SrbConcurrentBenchmark` measures concurrent put/get throughput on two cores. `SrbTest` checks integrity, allocation, boundaries, handoff and concurrency. |
| `Ws::poll` / [Ws.cpp](core/Ws.cpp) | 32-read batch bound; Linux `recvmsg` ancillary data or Windows clock per successful read; string append/erase, fragment buffering and callback dispatch before ring copy. Windows requests a 2 MiB kernel receive buffer; no implemented data-frame or aggregate-fragment byte cap. | `ClientBenchmark` exercises loopback framing but excludes TLS, concurrent consume and archival. Profile copying and polling as well as ring puts. |
| Queue strategies / [TradeQueue.cpp](core/TradeQueue.cpp), [DepthQueue.cpp](core/DepthQueue.cpp) | Mutex, virtual dispatch and shared_ptr lifetime; string/deque allocation; overlap adds regex and (depth) repeated simdjson parsing plus string sets/window equality. `get` copies and formats while locked. | Full queue suites; depth comparison timing case. Public state bypasses synchronization if external callers use it directly. |
| Feeder / [QFeeder.cpp](core/QFeeder.cpp) | Shared consumer CPU across streams; 16 iterations of one srb0 attempt followed by one srb1 attempt, at most 32 records per queue/pass; no timestamp comparison; an empty peer does not block reads. Busy scan plus queue contention; large records can change fairness and ring occupancy. | No active end-to-end multi-stream/backpressure test. |
| Collector / [DataCollector.cpp](core/DataCollector.cpp) | Unbounded accepted deques and per-pair array strings; full arrays coexist with RAM ZIP payload during upload. One slow save delays all streams' next collection. | No active persistence/integration coverage; bounded SRB does not bound process memory. |
| ZIP / [ZipWriter.cpp](core/ZipWriter.cpp) | DEFLATE level 9, 1 MiB input chunks, 32 KiB output buffer, CRC, explicit little-endian ZIP64 structures. Output callback consumes borrowed buffer synchronously. | No active ZIP interoperability/crash test. Any compression change affects RAM, collector cadence and cloud payload. |
| Build / [CMakeLists.txt](CMakeLists.txt) | Release host-ISA optimization, precise FP, automatic streaming stores disabled. | Configured options are not throughput evidence; host-targeted binaries require compatible execution CPUs. No project manual SIMD/unrolling/prefetch path was found in the active sources. |

## Configuration and external boundaries

[DataSinkCfg::fromFile](enums/DataSinkCfg.cpp) requires `sCfg` with `connTimeOutS`, `uploadRetryIntervalS`, `emergencyRetryIntervalS`, `downstreamCpu`, six `ingressCpus`; programmatic callers must initialize these too. `validate` lowercases pairs, rejects invalid/duplicate names or >1024 pairs/active market, checks times and creates output directory. Facade constructs pools before its own validation; CLI validates first.

Config path / `savePath` resolve from cwd; `sourcePath` is absolute display metadata. Relative `blobConnParamsEnv` resolves from JSON directory. BlobConnParams owns credential parsing: explicit JSON endpoint/bucket > file > environment filling absent fields (not present-but-empty values). URLFactory owns raw `@trade` / `@depth@100ms` URLs and uppercases only a local REST pair copy.

On Linux, `sCfg.wsNic`, `snapshotNic` and `bucketNic` select local interfaces for both WebSocket CIDs, REST downloads
and all S3 requests (including spool recovery), respectively. JSON interface indices resolve to names at startup.
[Network.cpp](core/Network.cpp) sets `CURLOPT_INTERFACE` with the `if!` prefix only for nonempty names.
Omitted or empty settings keep OS routing. Windows requires empty or omitted settings.

The six optional [WebSocket IP fields](README.md#configuration) in `sCfg` accept one IPv4 or IPv6 address per stream.
Empty or omitted fields preserve normal resolution. [Client.cpp](core/Client.cpp) indexes `cliIps` and `cliCpus`
with the same `apSrbIdx` for both CIDs. The order is Spot, USD-M and COIN-M trades, then depth in the same market order.
[Ws.cpp](core/Ws.cpp) owns the `CURLOPT_RESOLVE` list until handle cleanup and bypasses
environment proxies for pinned connections. TLS and HTTP retain the URL hostname. REST and uploads are unaffected.

[Dependencies.cmake](cmake/Dependencies.cmake) hash-pins curl 8.23.0, zlib 1.3.2, simdjson 5.0.5 (FetchContent/build artifacts). curl WebSockets are disabled; custom framing uses `CONNECT_ONLY` TCP/TLS. TLS: Schannel/Windows, OpenSSL/Linux; crypto: BCrypt/Windows, OpenSSL/Linux. `configureHttp` enables peer/host verification and TCP_NODELAY. `httpRequest` blocks in curl, caps response body at 32 MiB, supports optional stop callback and rejects non-2xx. No application deployment orchestration.

## Build and verification

The seven standalone benchmarks read their logical CPU assignments from [BenchmarkCpus.json](test/benchmark/BenchmarkCpus.json) at startup. See [benchmark CPU placement](README.md#benchmark-cpu-placement) for the role mapping and the command to run the suite.

[README.md](README.md#build): build commands. `BUILD_TESTING` defaults OFF. Enforced IntelLLVM Debug/Release flags: Windows `/Od /Zi` or `/O3 /QxHost`, both `/fp:precise /Qopt-streaming-stores:never`; Linux `-O0 -g` or `-O3 -xHost`, both `-fp-model=precise -qopt-streaming-stores=never`. Regression tests enable warnings-as-errors and undefine `NDEBUG`. Standalone benchmarks use the application's shared options directly, retaining `NDEBUG` in Release and assertions in Debug. Generated `CompilerInfo.hpp` embeds the matching Main.cpp command from `compile_commands.json`; startup also prints compiler macros. This excludes other units, linker and environment-injected options.

| Target / evidence | Source and actual scope |
| --- | --- |
| `URLFactoryTest` | [URLFactoryTest.cpp](test/test/URLFactoryTest.cpp): market URLs, raw trade/depth suffixes, Spot unit query, REST case conversion without input mutation, invalid cases. |
| `WsTimestampTest` | [WsTimestampTest.cpp](test/test/WsTimestampTest.cpp) delays loopback WSS reads, checks a completing fragment and queues three TLS records before polling. Linux verifies synthetic NIC timestamps, both socket modes and disabled TLS read-ahead, then requires hardware RX on loopback and checks failure before publication. Live ENA timing requires separate verification on EC2. Requires OpenSSL SSL development files and CLI. |
| `TradeQueueTest`, `DepthQueueTest` | [TradeQueueTest.cpp](test/test/TradeQueueTest.cpp), [DepthQueueTest.cpp](test/test/DepthQueueTest.cpp), [QueueTestSupport.hpp](test/test/QueueTestSupport.hpp): 17 trade / 26 depth compatibility cases, including queue state, timestamps and switching sequences. No-argument execution runs all cases; optional exact name selects one. |
| CTest queue suites | [Tests.cmake](cmake/Tests.cmake) registers `TradeQueueTest` and `DepthQueueTest` without arguments, running all 17 / 26 cases in their C++ execution order. Depth `test_comparison_algorithm_benchmark` times six puts over 1,000 runs; narrow comparison timing, not transport throughput. |
| `SrbManualTest` / CTest `srbManualTest` | [srbManualTest.cpp](test/test/srbManualTest.cpp): enqueue five synthetic trades, close then drain; prints payloads and checks count/empty. Not a concurrent or comprehensive byte-integrity test. |
| `SrbConcurrentBenchmark` / CTest `srbConcurrentBenchmark` | [SrbConcurrentBenchmark.cpp](test/benchmark/SrbConcurrentBenchmark.cpp) replays 10,000 real USD-M trade or depth records on two manually selected CPUs using a 1 MiB ring. A barrier starts the run. Producer and consumer record separate end times. The text report covers full-run throughput, retries, separately sampled producer latency and thread cycles. See [measurement definitions](README.md#srb-benchmark). |
| `SrbSimpleBenchmark` / CTest `srbSimpleBenchmark` | [SrbSimpleBenchmark.cpp](test/benchmark/SrbSimpleBenchmark.cpp) times single-threaded puts on the same fixtures with a 1 MiB ring. Each batch uses up to 75% of ring bytes and is drained outside the timed interval. |
| `WsParserBenchmark` / CTest `wsParserBenchmark` | [WsParserBenchmark.cpp](test/benchmark/WsParserBenchmark.cpp) measures input buffering and production frame parsing on one core. See [replay and timing boundaries](README.md#websocket-parser-benchmark). |
| `PointerVectorBenchmark` / CTest `pointerVectorBenchmark` | [PointerVectorBenchmark.cpp](test/benchmark/PointerVectorBenchmark.cpp) repeats 100 hardcoded trades in batches of 10,000. Timed puts store borrowed views and timestamps in preallocated slots indexed modulo capacity. Verification follows each batch. |
| `EndToEndBenchmark` / CTest `endToEndBenchmark` | [EndToEndBenchmark.cpp](test/benchmark/EndToEndBenchmark.cpp) pairs the production ingress path through a concurrent SRB consumer with a raw TCP sender-capacity control on the same cores. Requires three physical cores and OpenSSL server tooling. See [measurement boundaries and validation](README.md#end-to-end-ingress-benchmark). |
| `ClientBenchmark` (when its source is present) | `test/benchmark/ClientBenchmark.cpp` prints its CMake compiler command; loopback plaintext TCP -> actual WS/Client -> ring. 100k warmup, 10m prepared unique 224-byte payloads, three runs; 4 GiB ring plus frames (~6.2 GiB). CPU mapping hardcoded. Reports min/median/max/mean delivery times and those times divided by message count. Measures delivery after handshake, before post-run integrity/order drain; excludes TLS, queue filters, concurrent consumer and persistence. |
| `SrbTest` | [SrbTest.cpp](test/test/SrbTest.cpp): wrap/full/empty, lifetime copy, large payload, pending-close, allocation counters, seeded reference-FIFO comparisons with five payload size limits, timestamp peek, joined-producer handoff 400k-record concurrent producer/consumer checks with pauses, and Client failure publication/close propagation without a network connection. |
| `QFeederTest` | [QFeederTest.cpp](test/test/QFeederTest.cpp): CID mapping and alternation through real TQ/DQ with nearby/equal timestamps, timestamp-independent trade cutover with offsets up to 500 ms in either direction, unaligned backlog with either old CID, one-sided FIFO with regressing timestamps across multiple passes, and two concurrent producers with shutdown for either accepted CID. The backlog fixture verifies no trade cutover and depth cutover only when the old ring catches up to the exhausted peer's final window; all saved records come from the old CID. Synthetic cases do not establish live StreamSrv rotation or arbitrary-backlog synchronization. |
| **Unavailable** runtime/integration | Runtime/collector/Python integration sources and `core/ArchiveSegmentStore.cpp` are absent; [Tests.cmake](cmake/Tests.cmake) contains no targets for them. |

After configuring with `-DBUILD_TESTING=ON` and building selected targets, the existing offline CTest selection is:

```text
ctest --test-dir build/cli -C Debug -R "^(URLFactoryTest|TradeQueueTest|DepthQueueTest|srbManualTest|SrbTest|QFeederTest|WsTimestampTest)$" --output-on-failure --no-tests=error
```

Use `-C Release` for the other profile. Unfiltered CTest includes expensive benchmarks. [scripts/BuildLinux.sh](scripts/BuildLinux.sh) selects Linux x86_64 Intel tooling, builds serially, runs CTest excluding standalone benchmarks and checks runtime libraries. `.run/` provides application/benchmark Release configurations and a TradeQueue Debug configuration.

No reproducible current end-to-end report was found in tracked files; README's numeric figure lacks measurement attribution. [Architecture proposal](binance_architecture_v0_2/README.md), [DECISIONS.md](binance_architecture_v0_2/DECISIONS.md), [verification.json](binance_architecture_v0_2/verification.json): proposals/calculations/document checks, not achieved C++ throughput. FIXED-7, slabs/descriptors/reclaim and scale-out are not implemented here; its Linux inspection script is background tooling.

## Known uncertainties and documentation boundaries

1. **Documentation disagreement:** AGENTS/historical map describe Client reply handling; implementation comments it out. Non-stream JSON can fail in `streamName`/switching predicates. Inspect before asserting server-driven reconnect behavior.
2. **Cutover evidence:** synthetic feeder tests cover selected cutovers, but no active integrated test establishes CID generation safety, quiet-symbol progress or loss/duplicate guarantees for live rotations. Fixed ring alternation does not align backlogs and cannot guarantee matching TQ/DQ predicates for arbitrary offsets. Investigate `streamLoop`, both strategies and ring backlog together.
3. **Persistence evidence:** worker failure, blocked primary uploads, partial files and complete cloud persistence lack active integration coverage. Start with facade guards, `ArchiveOutput::finish`, S3 completion/abort.
4. **Performance attribution:** no current contention/allocator/TLS/topology/end-to-end profile establishes a bottleneck. Source mechanisms and isolated benchmarks do not prove production capacity or replace a memory-model audit after changes.
