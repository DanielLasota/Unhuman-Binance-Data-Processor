# Architecture v0.2 implementation

The implemented baseline is FIXED-7 from [DECISIONS.md](binance_architecture_v0_2/DECISIONS.md), with the user's explicit Python compatibility instructions taking precedence. The supplied architecture bundle is unchanged. Python source remains read-only.

## Compatibility decisions

- Original class/method/variable names are converted to PascalCase/camelCase. Stream codes, raw `@trade` feeds, URLs and timestamp units are retained.
- TQ uses the exact regex `"s":"([^"]+)","t":(\d+)`, previous-signature comparison, append-before-switch ordering and CID flips from Python.
- DDQ uses the exact removal regex `"E":\d+,`, per-CID bounded deques, exact window lengths, distinct stream counts and ordered string equality from Python.
- The architecture's proposed per-symbol acceptance FSM and `U/u/pu` replacement rules are intentionally superseded. The initial implementation used direct source comparison. The subsequent 2026-10-26 port adds all 45 Python queue tests; see the verification evidence in PROJECT_STATE.md.
- `updatePairsN` retains source behavior: TQ is a no-op; DDQ only adjusts existing comparison deque capacities. Subscription control explicitly resets the configured pair count outside overlap.
- Each queue retains the three-instance registration limit and raises `ClassInstancesAmountLimitException`. `clearInstances` now clears registrations even with live objects, matching the source tests. A mutex protects registration, counting, clearing and removal. C++ destructors unregister their own address; destroying an object forgotten by `clearInstances` cannot decrement the count of newer registrations. Unlike Python's strong-reference list, the C++ registry does not extend object lifetime. A strategy remains alive while a transition replaces it.
- The optional `globalQueue` argument borrows a `std::queue<std::string>*`, exposed as `srb`, for the source custom-transport contract. It must outlive the queue if accessed. `put`, `get`, `getNowait`, `empty` and `qsize` operate on the local queue, leaving the supplied queue untouched. `close` clears local messages and does not destroy caller-owned transport. With no argument, `srb` is null: production ingress transport is still owned outside the filters; no Python shared-memory creation is introduced.
- Filter `put` borrows input until its accepted queue is drained. The pipeline guarantees this through slab ownership. `get`/`getNowait` return materialized strings; the collector instead defers `_E` insertion to the archive.

## Memory and shutdown

`SpscRingBuffer<T>` requires trivially copyable descriptors and power-of-two capacity. Cursors occupy separate 128-byte-aligned regions, cache remote indices, and publish/reclaim using release/acquire. `SharedRingBuffer::putNowait` performs no mutex, CAS, allocation or syscall. It performs one explicit payload copy from a complete WS buffer/reassembly into a stable slab. Statistics publish per batch.

Normal and large free lists are constant-time. Each slab carries at most 64 descriptors; configured batch size defaults to 32. Partial batches publish after every socket drain and at shutdown. Accepted batches travel to the archive through separate per-lane SPSC rings. Completion returns to the collector only after all selected bytes have been consumed by the archive worker; Backblaze data is copied into owned JSON buffers before the slab is reclaimed. The collector alone writes the ingress recycle ring.

Per-lane defaults are 128 × 256 KiB normal slabs plus four large slabs for messages up to 4 MiB. Six lanes reserve approximately 288 MiB of payload storage, plus descriptors, parsers, transport/reassembly and compression memory. Byte and descriptor limits are independent.

A full `putNowait` returns false without consuming the new message. The live client treats exhaustion as a fatal overrun, records a gap and stops ingress. Published batches drain when downstream remains healthy. Parser/compression/disk failures also stop the sink and cause a nonzero exit; accepted RAM data is not automatically durable. There are no silent overwrites or drops.

Collector fairness is four batches and `drainBytes` per lane per pass, with at most one batch of byte-budget overshoot. Archive drains one batch per lane per pass. Idle workers briefly sleep so downstream work can share CPU 0. Old and new sockets run on the same lane owner.

Normal shutdown stops ingress, flushes final batches and drains collector/archive. Backblaze final segments perform their ordinary upload/retry/fallback sequence, which can delay joining the archive and snapshot workers. Primary uploads retain the 120-second timeout per request and five attempts with configured retry delays; a multipart upload has multiple requests. After draining, shutdown cancels EmergencySender requests/retry waits, retaining its unfinished uploads locally for restart. Curl checks emergency-upload cancellation through its progress callback; multipart cleanup has a separate five-second timeout. There is no crash handler or destructor-triggered RAM archive dump.

## Rotation and subscription control

Ordered control records precede candidate messages. Monotonic connection generations identify acknowledgements; Python's boolean CID still selects the accepted source. An ACK from a previous rotation cannot confirm a new one. Old sockets close after the matching acknowledgement; already queued old records still pass through the original filter.

Ordinary disconnects record a continuity gap and reconnect with a fresh generation. Failure during overlap or expiration of `overlapTimeoutSeconds` stops the stream with an explicit error instead of making an unverified cutover. Configuration leaves overlap/handshake time before the documented 24-hour connection lifetime.

`updateSubscriptions` queues changes to both feeds of an existing market. Changes apply between overlaps through an ordered subscription version and reconnect. This records a gap and does not promise seamless coverage. The snapshot schedule retains the startup pair list.

## Persistence and recovery

JSON is streamed as `[object,object,...]`. Raw objects and trailing whitespace are retained; `_E` is inserted before the final closing token. Prices and quantities are not converted to floating point. Spot `_E` uses Python's rounded microseconds; Futures use rounded milliseconds. Snapshots keep millisecond `_rq`/`_rc`.

ZIP output has one JSON entry, DEFLATE level 9, CRC, ZIP64 sizes and a final central directory. Backblaze ZIPs are completed in RAM and uploaded directly. Each writer retains only its current completed ZIP through retries, without recompressing it. On exhausted upload retries, the exact same ZIP bytes are saved locally. Local JSON/ZIP output and emergency files use exclusive `.part` creation, then publish without overwriting an existing destination. Failed `.part` files remain for inspection and are never uploaded. Local close is not an `fsync` or power-loss durability guarantee.

The example uses a 60-second archive interval; `TimeCfg` retains Python's 180-second default. Local ZIP compression proceeds throughout the interval. For Backblaze, each active instrument/stream has an owned JSON buffer; closing a segment compresses and uploads it before proceeding to the next. Existing byte/record limits close files earlier. RAM usage grows with the number of active instrument/stream keys: each retains up to its segment limit (or one oversized record), plus string allocation capacity, one current compressed ZIP in the archive worker and independently one snapshot payload/ZIP. The disk spool budget does not bound these RAM buffers. The next timed flush is scheduled from completion of the previous flush using the monotonic clock, matching Python. There are no numbered archive windows or parts.

Compression, upload and retry run on the existing downstream archive/snapshot threads. Client threads, collector and SPSC ownership are unchanged. While the archive worker uploads, pending ingress data remains in the existing bounded channels. A sufficiently slow upload or outage can exhaust those channels and trigger the existing explicit overrun failure. No additional backlog queue or automatic RAM dump is introduced.

All archive names use the Python basename: `binance_<stream>_<market>_<pair>_<DD-MM-YYYYTHH-MM-SSZ>`, followed by `.zip` or `.json`. ZIP entries use the same basename plus `.json`. No random session ID, window/part suffix, manifest sidecar or archive/upload metadata log is generated. Stream filenames are assigned when their buffer opens. An archiver retains the last filename for each key and rejects an immediately repeated same-second name explicitly, including when a byte/record limit closes a file early. This prevents silently replacing that archiver's previous cloud object. Second-resolution names do not provide uniqueness between separate processes/restarts; independent writers must not share the same object namespace at the same timestamp.

Backblaze uses `savePath/spool/` only for emergency archive files. A shared 4 GiB default disk budget reserves each emitted fallback ZIP byte before writing, including startup backlog. Streams and snapshots share the budget. Successful primary uploads do not consume it or write local files. Exhaustion raises an explicit failure and retains existing files.

Stream archives and snapshots are standalone ZIPs. A successful upload response establishes remote commitment. EmergencySender uploads each completed ZIP, deletes that file only after success and releases its disk reservation. Older ZIP filenames are also recovered without requiring any sidecar. Existing local or remote manifests are not deleted automatically; non-ZIP files are ignored by recovery and existing local files still count toward the spool budget.

Backblaze uploads use SigV4. Objects up to 8 MiB use PUT; larger objects use sequential multipart with at most 10,000 parts. Memory uploads pass views of the completed ZIP; recovery file uploads use one 8 MiB read buffer. Both share the same multipart logic. Completion response bodies are checked even on HTTP 200. Failures attempt multipart abort; an outage can also prevent cleanup of remote parts.

DataWriter makes five primary upload attempts with `retryDelaySeconds` between failures, then saves the completed ZIP for EmergencySender. EmergencySender waits `retryIntervalSeconds` (default one hour) before each directory pass, including after restart, matching Python's schedule. Each recovery object also has five attempts, remains on disk on failure, and is retried in a later pass. Shutdown interrupts the emergency wait without a final upload pass. Orphan `.part` files require inspection and count toward the budget. Reupload after an uncertain response uses the same object name/content.

## Transport, clocks and deployment

The custom WebSocket layer validates HTTP upgrade status/hash/headers, rejects unnegotiated extensions, handles fragmented messages/control frames, enforces canonical lengths and size limits, validates UTF-8, masks client frames, and responds to ping/close. TLS and hostname verification remain enabled. `caFile` supports a private/test CA without bypassing checks. Plain WS is limited to loopback fixtures.

Curl provides nonblocking TCP/TLS connect-only transport and HTTP, using Schannel on Windows and OpenSSL on Linux. Buffered plaintext drains before waiting. Nanoseconds are sampled immediately after plaintext receive; fragmented messages use the chunk completing the message. Descriptors label this `UserRxChunk`, with plaintext-chunk scope. This is the architecture's user-space fallback, not a NIC/kernel timestamp or zero-copy receive claim. `_E-E` is not claimed to be pure network latency.

Ingress CPU IDs default to 1–6. Application-owned downstream threads and the `run` caller use CPU 0. These are logical IDs, not physical-core isolation; affinity does not control interrupts, SMT siblings, hypervisor scheduling or transient resolver threads created by the transport. Set `pinThreads=false` for fixtures or customize the CPU mapping.

SCALE-OUT, kernel timestamp provenance and DPDK/AF_XDP/io_uring bypass remain the design's subsequent measured alternatives. The current implementation makes no 100M/s or world-record guarantee. Linux code paths, long-duration production behavior and a real authenticated Backblaze bucket were not verified on this Windows host.

## Running

Run the application without arguments from `bin/`, or use the shared CLion run configuration:

```powershell
../build/cli/Release/UnhumanBinanceDataProcessor.exe
```

`Main.cpp` loads the explicitly selected absolute `bin/Config.example.json` path. Edit that path when moving the checkout. Relative output paths resolve against the working directory; CLion uses `bin/`, placing the example output in the project `dump/` directory.

The main thread sleeps while the sink runs, with no time limit. The current entry point handles SIGINT/SIGTERM by leaving the wait loop and calling `stop()` to join workers and propagate failures. Successful shutdown logs final counters; exceptions log an ERROR and return a nonzero exit code. Forced process termination cannot perform that shutdown. There are no CLI options. Configuration uses camelCase; `runtime` exposes memory limits, timeouts, CPU mapping, snapshots, CA and endpoint overrides.

Console output uses UTC timestamps with three fractional digits and `Z`, a service label, the actual process ID and INFO/WARNING/ERROR severity. Service labels describe threads' roles rather than separate processes. INFO writes to stdout and warnings/errors to stderr; complete multiline records are serialized through one mutex. Logo output respects `showLogo`; the effective configuration always prints without blob connection parameters or endpoint override values. Runtime-owned pointers are omitted. No log files or rotation are introduced. Successful WebSocket switching is logged only after the matching collector acknowledgement and old-client closure; these logs do not change queue predicates or continuity JSONL formats.

For Backblaze use `saveTarget: backblaze` and the original variables `BACKBLAZE_ACCESS_KEY_ID`, `BACKBLAZE_SECRET_ACCESS_KEY`, `BACKBLAZE_ENDPOINT_URL`, `BACKBLAZE_BUCKET_NAME`. The optional JSON `envFile` selects a file containing these assignments. Absolute paths are supported; relative paths resolve against the JSON configuration directory, independently of the working directory. The example selects `C:/Users/daniel/Documents/env/binance1-test.env` and retains local JSON output until `saveTarget` is changed to `backblaze`.

`fromFile` reads the selected file once, directly into `BlobConnParams`, without modifying process environment variables. Explicit nonempty endpoint/bucket values in JSON `blobConnParams` override the file; file assignments override process variables, which fill only missing fields during Backblaze validation. Empty file values do not fall back to process variables and fail Backblaze validation. An absent or empty `envFile` preserves environment-only loading. A specified unreadable or malformed file fails configuration loading even for local output. Neither file contents nor credentials appear in configuration logs or parser errors.

The dependency-free file reader supports UTF-8 with an optional BOM, LF/CRLF, blank lines, comments, optional `export`, whitespace around `=`, single/double quoted literal values and trailing comments. An unquoted `#` starts a comment only at the beginning of a value or after whitespace. Duplicate assignments use the last value; unrelated assignments are ignored. Multiline values, quote escaping, interpolation and shell execution are not supported. Bare `s3.<region>.backblazeb2.com` endpoints gain `https://` during Backblaze validation; the S3 client's existing endpoint validation still applies.

Use a separate `savePath` for test and production runs because recovery uploads existing spool files to the currently selected bucket. `RuntimeTest --check-config <path>` validates configuration and constructs the Backblaze client without starting workers or making network requests.

`run()` returns after thread creation. Keep the facade alive until `stop()` joins workers. Observer views are callback-scoped. `BinanceDataListener` serializes notifications; `shutdown` inside a callback signals, while external shutdown joins. Destroying the listener from its own callback is unsupported.

## Verification

`ArchiveUploadTest` runs a loopback S3 fixture against the existing RuntimeTest executable. It independently verifies SigV4, ZIP CRC/JSON and timestamps; checks plain Python filenames, same-second collision rejection, timed rotation, local JSON/ZIP output, primary RAM uploads, identical retry/fallback bytes, five attempts, delayed recovery/removal, old ZIP recovery without sidecars, snapshot success/fallback, spool exhaustion, multipart completion/abort and file recovery; and checks that destroying an unflushed store does not dump RAM to disk. It uses dummy fixture credentials and no real cloud account.

The original three Debug/Release CTest entries covered URL construction; full/empty/wraparound; 400,000 concurrent variable-sized payloads with consumer pauses and reclamation; final partial batches; exclusive files; spool limits; trusted/untrusted TLS; malformed WS frames; ping/pong/close; ZIP64/CRC; six local WSS lanes; large messages; snapshots; actual JSON/ZIP files; independent SigV4 verification; multipart completion/abort; retry; manifests and shutdown. These were the historical pipeline checks. The current no-argument application entry point is incompatible with the existing IntegrationTest CLI harness; that entry is excluded from current queue validation.

All 18 TQ and 27 DDQ Python cases are now included, covering source registration/reset behavior, custom transport identity, local FIFO operations, old/new CID filtering, comparison windows and eviction, duplicate streams, event timestamp removal, repeated rotations and the original 1,000-run benchmark.

The queue ports preserve the exact Python method names (including typos), source order and JSON string values, including indentation and trailing whitespace represented by escaped C++ literals. Unused Python configuration dictionaries remain as unused JSON strings with identical contents. Test helpers use the existing simdjson DOM parser to compact JSON; expected timestamp insertion is independent of production `withReceiveTimestamp`, and expected event removal parses the JSON and omits the data object's `E` field independently of the production regex. Python `IndexError` maps to C++ `std::out_of_range`. Source `deque(maxlen=3)` expectations use `std::deque` value equality; actual window eviction is exercised through the production strategy. Scope exit replaces Python object deletion. No new test cases or assertions are added to these two suites.

`RuntimeTest --benchmark` pins producer/consumer to logical CPUs 1 and 2. It measures in-memory payload copy/read/check plus deliberate pauses, not descriptor-only or WSS throughput. No competitive baseline was measured. See [PROJECT_STATE.md](PROJECT_STATE.md) for actual results and live Binance evidence.

References: [RFC 6455](https://www.rfc-editor.org/rfc/rfc6455), [curl connect-only](https://curl.se/libcurl/c/CURLOPT_CONNECT_ONLY.html), [nonblocking receive](https://curl.se/libcurl/c/curl_easy_recv.html), [SigV4](https://curl.se/libcurl/c/CURLOPT_AWS_SIGV4.html), [Backblaze S3 API](https://www.backblaze.com/docs/cloud-storage-call-the-s3-compatible-api).
