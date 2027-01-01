# ENA migration measurements

**Decision.** The secondary ENA received four live Binance subscriptions through DPDK, including reconnects and rotations. The current host is unsuitable for production. It has two physical cores, no IOMMU group and large scheduling stalls. A controlled reset interrupted collection. Only an isolated test used VFIO no-IOMMU. [Deployment, diagram and rollback](../../../README.md) · [Runtime and failure policy](../../../MAP.md).

## Target and experiment boundaries

* EC2 c8i.xlarge, KVM, Xeon 6975P-C, SMT pairs 0/2 and 1/3, NUMA 0, 7,966,080 KiB RAM, 2.7 GHz TSC, Amazon Linux 2023.12.20261219, 6.18.65-135.196.amzn2023.x86_64, ENA 2.17.4g. IntelLLVM 2025.3.3 Release, OpenSSL 3.5.8, DPDK 26.11, lwIP 2.2.1. Rebuild with the [pinned dependencies](../../../cmake/Dependencies.cmake).
* Device 0 remained on Linux for SSH, DNS, IMDS, NTP, HTTPS and upload. Device 1 shared the /20 and gateway, with its own source rule and DHCP routes. During each trial only the secondary PCI function was bound to VFIO. Inspection covered IMDS indices, PCI, MAC, IPv4, routing, process descriptors, interface bytes, PMD counters and HTTPS source. The kernel's timestamp filter was off on both ENAs and stayed off on device 0. There was no second PHC device. The first 48 TCP SYNs had no answer before egress for device 1 became available.
* [AWS instance specifications](https://docs.aws.amazon.com/ec2/latest/instancetypes/co.html) give 1.875 Gbit/s baseline and 12.5 peak. Both ENIs consume [instance limits](https://docs.aws.amazon.com/AWSEC2/latest/UserGuide/ec2-instance-network-bandwidth.html). No allowance-exceeded signal appeared in the inspected counters. PPS ceiling, burst credits and sustained external capacity remain unmeasured. No resize or VPC change was made here.
* For 8 vCPUs evaluate c8i.2xlarge (four physical cores, 3.75/15 Gbit/s). Four workers, PMD, QFeeder and compression will still contend. For physical isolation provision at least eight actual cores on a suitable NUMA node. Assign one each to PMD, four Clients, downstream, housekeeping and overlap. The current overlap shares its lane CPU. Require a verified dedicated IOMMU group, PHC and hardware RX support before production. A larger virtual CPU count alone cannot provide DMA isolation. A possible qualification host is c8i.metal-48xl, subject to cost approval, [AWS ENA driver requirements](https://github.com/amzn/amzn-drivers/blob/master/userspace/dpdk/README.md) and an actual audit. Neither candidate was tested.

**Stack choice.** The [lwIP raw API](https://www.nongnu.org/lwip/2_1_x/group__tcp__raw.html) permits one independent stack per worker, direct receive credits, timers and a nonblocking [OpenSSL BIO](https://docs.openssl.org/3.5/man3/SSL_read/). It keeps a stamp with each delivered pbuf chain. [F-Stack](https://github.com/F-Stack/f-stack/releases) includes a FreeBSD stack and supports timestamp propagation. It would also require reconciling its bundled DPDK, socket semantics and event loop with the archive timestamp and process contracts. A shared service such as [VPP](https://docs.fd.io/vpp/26.02/aboutvpp/featurelist.html) would add session IPC and another scheduler. No latency ranking was measured for these alternatives. [EAL secondaries](https://doc.dpdk.org/guides/prog_guide/multi_proc_support.html) require coordinated memory mappings and queue ownership. Four queues cannot guarantee a distinct queue for a fifth overlapping flow or correct delivery after an RSS collision. The selected primary copies each packet to a bounded per-connection link and the worker copies to lwIP. The cost includes two process handoffs on the ACK path.

## Live verification

The [ENA PMD](https://doc.dpdk.org/guides/nics/ena.html) reported four queues per direction, 8,192/1,024 maximum RX/TX descriptors, 4,096/1,024 configured, RETA 64, offload masks 0x600e/0x1800e, LLQ 128 B and low latency placement. PAT showed write combining over the LLQ BAR. RSS hash field selection was unsupported (default 0xc30). Key and RETA readback worked. A local port search biased each flow to its lane. The software filter still checks the actual tuple. [LiveQueues.tsv](LiveQueues.tsv) lists observed RX counts per flow and TX totals checked against per-queue PMD counters. Forced collisions on queue 3 were tested offline. The receive pool holds 32,767 mbufs with a 256-entry cache. The minimum sampled availability in trial6 was 16,387.

| Run (UTC on 2026-12-31) | Source and workload | Published / saved | Observations |
| --- | --- | --- | --- |
| trial4, 15:34 | 4f3b051, BTCUSDT, rotation after 18 s | 10,026 / 10,018 | 8 sessions on preferred queues, RX/TX 4,311/2,701. Overlap is consistent with the difference of 8. This run lacks a per-ID trace to prove it. |
| trial5, 16:48 | f2a5258 with probes, BTCUSDT, rotation, snapshots and B2 | 5,896 / 5,856 | 40 surplus publications matched duplicate IDs across CIDs. Two rounded stamps ambiguous for latency. 2,948 TCP packets with good IP and TCP checksums and RSS, 8 ARP, 1 filtered. |
| trial6, 16:56 | da68026, stock PMD, 18 Spot and 19 USD-M pairs | 26,446 / 26,446 | 74 files, 4,754 / 3,471 / 12,737 / 5,484 messages. RX 15,237, TX 8,865, no missed packets, descriptor errors, invalid stamps, pbuf failures, gaps or Zero Window. |
| pair-check, 18:03 | 7ffeeeb with probes and isolated e5e39f9 reference, BTCUSDT, snapshots and B2 | 4,212 / 4,212 | 3,580 reference records matched payload and ID. 1,656 of 1,665 matched Spot trades differed in exchange E. Zero unexplained records. |

On 2027-01-01 at 23:12 UTC, **final-live** on a12dc00 with probes ran alongside the same historical reference after both soaks ended. The live DPDK lanes saved 3,912/343/2,467/337 records, all 7,059 published. All 6,110 reference events matched by payload and ID. Only 7 of 3,336 Spot trades and none of 299 Spot depth events had equal E. All 2,475 matched USD-M events had equal E. There were 3,105 TCP packets, 5 ARP, 2,050 TX completions, no missed frames, invalid stamps or unexplained publications. The primary carried four HTTP 200 snapshots, one verified 10,152,984-byte multipart upload, reference traffic and management. Linux counters increased by 14,464,991/11,062,700 RX/TX bytes with zero drops. All four DPDK workers had zero socket descriptors. Both routes and rules matched exactly after rollback.

At 23:25 **final-shared** on 414df51 repeated this paired experiment. All 5,506 reference events matched ID and payload apart from E. DPDK saved 6,250/6,250, no overlap. RX→SRB p50/p99 were 0.836/6.24 ms, RX→QFeeder 3.25/16.00 ms. The simultaneous kernel reference measured 1.29/17.46 and 8.59/41.66 ms using software RX. The separate sessions competed for the same logical CPUs. Market, peer and scheduling differences prohibit attributing the change between live runs to the patch.

At 23:26 **final-stock** used the stock driver, stage probes on 414df51, no reference traffic and an 18 s rotation. Each of 8 flows landed on its predicted queue, with 2,960 matched TCP packets and 8 ARP. After rotation 5,992 of 5,999 were archived. All 7 extra publications matched overlap IDs and 2 rounded timestamps were ambiguous. All 4 Pongs reached the PMD within 41–73 µs of hardware RX. RX→SRB p50/p99 were 17.8 µs/2.29 ms. RX→QFeeder p50/p99 were 25.9 µs/14.69 ms. Peak PMD maintenance interval was 13.42 ms. Both runs had four HTTP 200 snapshots, a verified 10,152,982-byte B2 ZIP on the primary ENA and zero reported NIC errors, missing stamps or unexplained records. Both restored driver, routes, rules, hugepages and VFIO. Read the signed timing samples with the PHC bounds in Clock.tsv. Hardware RX does not establish sub-microsecond accuracy.

Two more 35 s trials tested a separate QFeeder on the current two-core host, with all four clients on one logical CPU. PMD 1 and downstream 0 were unchanged. At 23:32 **split-2** (clients 2, QFeeder 3) published 7,872 and saved 7,868. At 23:33 **split-3** (clients 3, QFeeder 2) published 8,940 and saved 8,907. All 4 and 33 surplus publications matched overlap IDs. Each trial completed eight WSS sessions, four HTTP 200 snapshots and a 10,152,984-byte multipart ZIP verified by GET. Each passed both snapshot bridges and full network rollback. No NIC errors or missing stamps. In the two runs RX→SRB p50/p99 were 21.8 µs/0.935 ms and 15.5 µs/7.01 ms. RX→QFeeder p50/p99 were 25.8 µs/3.70 ms and 19.1 µs/7.01 ms. CPU times were 104.06 and 104.58 s. The instrumented service used 272/271 MB in cgroup samples during upload. The first trial's maximum maintenance gap was 21 ms. There is no controlled winner for four vCPUs. Keep the two receiver CPU default for that size.

All four lanes used TLS 1.3, AES-128-GCM, SNI, hostname and certificate checks, scale 5 and SACK on trial6. During deliberate shutdown Binance could return Close 1000 and TCP FIN without TLS close_notify. OpenSSL recorded unexpected EOF (0xa000126, status 3). This is an unclean TLS close even when the stream was complete. Worker descriptors were inspected while connected. An offline `strace -ff -e trace=%network,execve,capset,prctl,sched_setaffinity` of RotationTest covered ten worker execs, with no worker network syscalls.

**Resources.** Trial6 consumed 71.045 CPU seconds in 35.480 s. A systemd sample showed 70,160,384 bytes in memory.current, parent 39,692 KiB RSS at 95.8% CPU, workers 20,424–23,472 KiB each at 24.3–27.3%. Shared mappings overlap in RSS. The separate reservation was 128 × 2 MiB. Peak SRB was 165,506 bytes, minimum advertised window 1,009,504, peak pbuf count 34. Maximum worker timer and PMD maintenance gaps reached 60.14 and 51.00 ms during concurrent local testing. The 100 µs and 1 ms service targets are not wall-clock guarantees.

**Descriptor sampling.** The driver returned zero for queue count and -95 for descriptor status. [EnaProbe](../EnaProbe.py) sampled a diagnostic PMD. [Ena.tsv](Ena.tsv) records nonempty completion depth, refill demand and outstanding TX descriptors. Trial5 peaks by queue were RX ready 19/8/42/10, pending refill 256/256/263/258 at threshold 256 and TX 11/6/31/10. These samples cannot rule out unsampled peaks.

**Linux path.** Trial5 fetched Spot and USD-M snapshots in 42 and 41 ms, 320,052 and 42,103 bytes, while writing one 10,152,982-byte synthetic multipart ZIP. Primary RX rose by 11,532,108 bytes and TX by 10,834,827 including other management traffic. A separate process pinned to the downstream CPU used the sink's DataWriter and S3Client. Single-part and multipart transfers and signed readback matched recompressed bytes. The paired run included four HTTP 200 snapshots and another verified multipart upload. The unsafe diagnostic sink itself had no cloud credentials. The production upload path was also exercised against a loopback HTTPS fixture with failure injection.

### Time and paired attribution

ENA advertised RX hardware timestamps, dynamic offset 96, flag 8388608. All accepted live TCP stamps were present. [AWS hardware timestamps](https://docs.aws.amazon.com/AWSEC2/latest/UserGuide/set-time.html) are in epoch nanoseconds. [Clock.tsv](Clock.tsv) compares the primary ENA PHC to CLOCK_REALTIME. Three 40-sample sets at 10 Hz had midpoint-minus-PHC medians −10,322.5, +1,233.5 and −4,872.5 ns. Median read brackets were 12,232, 7,529 and 9,331 ns. Maximum reported PHC error bounds were 28,735, 28,682 and 29,635 ns. Both APIs report 1 ns resolution. NTP tracking and a shared Nitro time source do not independently establish secondary timestamp accuracy. Keep signed differences including negatives. In pair-check RX to PMD reached −7,817 ns.

[Pipeline.tsv](Pipeline.tsv) uses nanoseconds, nearest ranks, p99−p50 jitter and a dash for insufficient tail samples (fewer than five observations beyond a percentile). Raw RX uses the packet completing the contiguous authenticated record. See [timestamp semantics](../../../MAP.md#rx-timestamp-semantics). PMD dispatch precedes the link copy. TCP is the lwIP receive callback. Plaintext follows SSL_read, frame precedes the callback, SRB completion follows release publication and consumer follows the SRB copy. The SRB-to-consumer upper estimate starts before the release store. PMD submission marks driver acceptance. No hardware TX timestamp was available. ACK intervals cover cumulative data acknowledgements seen by the probe. A Pong is matched to the next payload transmission after parsing a Ping. The probes add clock reads and buffered stores.

Trial5 RX→SRB p50/p99/max were 16.740/55.298/68.878 ms. RX→QFeeder was 20.432/61.615/77.901 ms. TCP→plaintext p50 was 26.4 µs, plaintext→frame 627 ns and frame→SRB 71 ns. First TCP callback→ACK generation p50/p99 was 11.3/68.2 µs, but first callback→PMD acceptance was 7.68/40.00 ms. Four Ping→PMD intervals spanned 11.9–31.6 ms. Concurrent soaks and process sharing dominated these trials. This is evidence of a scheduler bottleneck and a production risk.

In final-live, the DPDK RX→SRB p50/p99 was 11.42/41.87 ms and RX→QFeeder 12.32/48.57 ms. The reference software RX→SRB was 2.69/27.17 ms and RX→QFeeder 12.68/41.59 ms. These whole-session summaries include different sample counts. Per-event results are in Pipeline.tsv. NIC→dispatch had a −3,545 ns median. Across 480 concurrent PHC reads the median midpoint difference was −8,374 ns with an 11,371.5 ns read bracket and maximum reported bound of 30,817 ns. No offset was subtracted. Maximum PMD maintenance gap was 24.91 ms and worker timer gap 60.10 ms with eight competing subscriptions.

The historical comparison used the same pinned remote IPv4 per market with separate connections and NICs. The old code recorded Linux software RX timestamps in an isolated diagnostic export. [ArchiveAudit](../ArchiveAudit.py) pairs by market, stream, symbol and ID, checks content excluding E, and splits equal and unequal E. RX−E includes exchange timing, network conditions and clock uncertainty. RX→SRB and RX→QFeeder measure local delay from different hardware and software capture points. The paired results cannot establish a causal NIC latency advantage.

## Replay and tuning

The pre-migration e5e39f9 kernel loopback TLS→WS callback medians over 15 × 1 million were 17.426 and 1.569 million messages/s for trade and depth. Through the SRB consumer the medians were 10.027 and 1.163. A later CPU profiling pass on depth failed with BufferOverrun. [Paired.tsv](Paired.tsv) instead alternates the same prepared TLS 1.3 AES-256-GCM ciphertext **sizes** and message counts across the isolated historical sender and the new net_ring fixture. Each uses its own TLS keys. The timed region starts at sender release and ends after the last SRB get. CPU 0 sends, CPU 1 receives, CPU 2 consumes on CPU 0's SMT sibling. DPDK polling and the peer stack share the sender CPU. This measures a local pipeline including different sender work.

| Initial 7 paired runs, million completed messages/s | Median trade (range) | Median depth (range) |
| --- | --- | --- |
| Linux TCP loopback | 8.998 (8.336–9.920) | 1.166 (1.120–1.213) |
| DPDK net_ring with lwIP | 7.596 (7.370–8.124) | 0.950 (0.908–0.966) |

After both long tests ended, seven new interleaved pairs on a12dc00 gave Linux medians 8.519/1.120 and DPDK 8.235/0.973. The DPDK ranges were 6.899–8.737 and 0.969–0.980 versus 8.321–9.821 and 1.103–1.212 for Linux. Both delivered every measured message. No local speed advantage was demonstrated.

[Replay.tsv](Replay.tsv) uses a second harness. CPU 0 drives TLS, the virtual NIC and SRB drain. CPU 1 runs the worker. Each run warms 10,000 records, checks all bytes and order, counts accepted and consumed messages, and requires an empty SRB. The timestamps are synthetic packet enqueue times. p999 and p9999 denote p99.9 and p99.99, all in ns. Hardware cycles count the worker in user mode including polling. Bytes in MiB/s are payload. The bytes column covers virtual RX. An offered rate of zero means saturation. Saturation includes sender and receiver. These short runs do not establish long-term ENA capacity.

| Initial saturation, median of 3 × 450,000 | Trade | Depth |
| --- | ---: | ---: |
| Mmsg/s, MiB/s, Mpps | 7.328 / 1172 / 0.926 | 0.731 / 1602 / 1.221 |
| cycles per message / RX packet | 530 / 4,189 | 5,313 / 3,181 |
| RX→SRB consumer p50 / p90 / p99 ns | 11,513 / 14,102 / 18,374 | 12,118 / 14,040 / 18,262 |
| p99.9 / p99.99 / max ns | 37,854 / 58,589 / 60,658 | 32,456 / 44,528 / 114,200 |
| p99−p50 ns | 6,768 | 6,341 |

With a fixed record schedule, 7.0/0.65 Mmsg/s achieved 6.999/0.650. At 7.5/0.75 the rates were 7.271/0.731, with p99 sender lag of 1.88/16.54 ms. The initial service-time percentiles omit that backlog. Current paced runs also report scheduled record→consumption, keeping original due times for late records. Do not add separate percentiles.

The fresh 3 × 450k sweep on a12dc00 saturated at 7.209/0.735 Mmsg/s, 537/5,284 worker cycles per message, 4,247/3,164 per packet. [Scheduled.tsv](Scheduled.tsv) includes queueing since the start of the TLS record's scheduled arrival. At 5.5M trades/s the median run p99 was 39.5 µs. At 7.0M it was 363 µs. At 7.5M it reached 1.66 ms and completed 7.30M/s. At 500k, 650k and 750k depth/s the corresponding p99s were 179 µs, 2.41 ms and 7.38 ms. At 750k throughput was 740k/s. The worst 750k run had p99 above 35 ms. These are short-run saturation observations.

A separate probe replay of 100k records per stream and 98,304 control-burst payloads is included in Pipeline.tsv. The 1,024 burst Pongs had RX→driver p50/p99/max of 409/441/469 µs. All instrumented outputs matched PMD accepts. Probe overhead is substantial. The control test has no consumer trace. The adaptive tests time SRB reads in the local driver thread.

| Decision and recorded experiment | Evidence |
| --- | --- |
| Adaptive delayed ACK with 50 µs flush target | Five held-out runs of 500k at 5M/450k. Adaptive versus immediate gave 36,903/477,829 versus 68,505/917,799 ACKs. p99 was 18.76/18.28 versus 20.14/19.53 µs. |
| 16 MSS window update with early low-credit reopening | Swept 1/2/4/8/16/32 MSS. Five paced 350k rechecks at 5.5M/500k reduced ACKs from 25,834/334,489 at 2 MSS to 22,122/292,557. p99 moved from 18.97/18.91 to 17.73/19.00 µs. |
| Poll at most 16 packets, process immediately | Five 300k runs each at 4/8/16/32/64. Adaptive at 4 had 63/54 µs p99 against 19/19 at 16. At 64, trade throughput rose to 7.64 from 7.29, depth fell to 0.689 from 0.705. A shorter bound limits time between control checks. |
| Keep pooled receive copies | Nine paired 500k runs. Custom pbuf ownership with 8,192 slots lowered 7.505/0.744 to 7.141/0.713 Mmsg/s and raised trade p99 from 18.21 to 20.26 µs. |
| Keep ordinary copies and WS parser | Seven 300k runs each. Prefetch distances 1/2/4/8, bulk mbuf release, alternate copy, direct read and special-casing common frame headers had mixed throughput and tail results. No repeatable joint improvement established. |
| Compare full depth windows before extracting stream names | A 19-symbol mismatch then cutover fixture made 6,038 calls, admitted 3,019 and reduced stream-name parses from 228,038 to 19. In [12 interleaved runs](DepthCutover.tsv) the full 6,038 calls took 313.78 ms (311.07–329.64) before and 17.76 ms (17.40–18.39) after. Interleaving equality and uniqueness took 18.02 ms. CPU 1, 14,565,912 bytes, 3,000 mismatches per CID then 19 matches, exact FIFO and cutover checks. Only the queue operation was timed. |

[Checksums.tsv](Checksums.tsv) compares synthetic mbufs marked GOOD for both IP and TCP against full lwIP rechecking in an isolated variant. Seven 300k pairs at saturation improved throughput from 7.277 to 7.482 M trades/s and 0.684 to 0.710 M depth/s. At 5.5M trades/s the p99 moved from 18.07 to 18.72 µs. At 500k depth/s scheduled p99 rose from 245 to 267 µs. The paced tail did not establish an advantage.

[SharedCpus.tsv](SharedCpus.tsv) covers six alternating passes of four simultaneous streams with 49,152 messages per lane. Clients 0/3 shared CPU 1 and 1/2 shared CPU 3, the PMD peer ran on 0 and QFeeder on 2. The measured window spans first virtual RX through final QFeeder read. A requested scheduler slice of 100 or 500 µs under SCHED_OTHER left the median p99 near 10 ms. Yielding after 64 idle polls changed p99 from 9.98 to 1.84 ms and median throughput from 1.052 to 1.158 Mmsg/s. Median message delay increased from 27.6 to 39.5 µs. These experimental binaries predate the last pressure fixes.

Three subsequent tests on the a12dc00 pressure path used 768 TLS writes per lane and one Ping per write. All 384 runs verified the full input counts, IDs in order, 3,072 Pongs and successful close on four lanes. [Idle.tsv](Idle.tsv) sweeps yields after 8–1,024 empty polls against uninterrupted polling. [Notify.tsv](Notify.tsv) compares yielding periodically with a PMD counter hint checked every 1, 8 or 32 idle polls. In sparse 1 ms batches, the 8/2,048 hint policy needed 21,276 median involuntary switches per test versus 441,285 at fixed 64. System CPU time fell from 356 to 153 ms. An 8/8,192 variant needed 8,586 switches but offered less frequent service to silent peers.

[HeldOut.tsv](HeldOut.tsv) changed the sizes and interval on fresh runs. Median per-run virtual RX→QFeeder times from ten interleaved passes are shown below. A shared CPU now yields on a peer hint every eight idle polls or after 2,048 quiet polls, provided the local RX ring is empty. Its 257 µs asymmetric p99 was 358 µs versus 612 µs at 8/8,192, with 9,285 versus 6,096 switches. These are scheduling hints on this 4-vCPU guest. Dedicated clients do not yield on empty reads.

| Messages per batch and interval | Continuous polling p50 / p99 | 8/2,048 hint p50 / p99 | Baseline → hint Mmsg/s |
| --- | ---: | ---: | ---: |
| 24 each, unpaced | 12.2 µs / 9.81 ms | 18.9 µs / 0.87 ms | 0.920 → 1.044 |
| 3 each, 257 µs | 170 µs / 11.05 ms | 7.61 µs / 0.58 ms | 0.0461 → 0.0467 |
| 2/48/4/24, 257 µs | 16.0 µs / 9.78 ms | 17.2 µs / 0.36 ms | 0.298 → 0.304 |

The busy median regressed. CPU time and context switches include startup and shutdown of all child processes. The throughput window starts at first virtual RX and ends at last QFeeder read. The due columns include sender backlog from the scheduled TLS write. The first two sweeps used 64 each unpaced, one each every millisecond, and 64/1/1/1 every millisecond. Replay with `RotationTest burst intervalUs n0 n1 n2 n3` in a probe build. Each lane sends 768 batches and retains the original due times on stalls. Timer gaps still reach milliseconds under contention.

No custom AVX-512 code, PGO, hand-tuned TLS cipher order, TLS early data, session cache, fixed busy waits to fill bursts or kernel fallback was adopted. Hardware AES and VAES are CPU capabilities. OpenSSL provider dispatch, allocation cost and resumption benefit remain unquantified.

A separate `EndToEndBenchmark adaptive depth 1000` streamed 10,000,000 measured payloads over one connection. All byte comparisons passed over multiple TCP sequence wraps. The peer sent 16,701,121 virtual packets (23,953,816,534 bytes including headers). Elapsed time was 13.405 s in the measurement window. No reported retransmissions or Zero Window, minimum advertised window 5,472 bytes, peak SRB 65,847 bytes, longest timer gap 414 µs and process maximum RSS 213,816 KiB. p99.99 was 558 µs despite p99 of 19.2 µs. See the wrap row in Replay.tsv.

### Compression and network contention

[Upload.tsv](Upload.tsv) covers five groups of four identical 120,000-message depth runs at 400k/s. CPU 1 ran the worker. CPU 0 shared the virtual PMD, sender and SRB consumer with the compression and upload process. DataWriter compressed a synthetic 17 MiB hex payload at level 9 and S3Client uploaded a multipart ZIP. Each download matched a recompressed archive. Millisecond brackets verified that each replay fit entirely in its intended phase. All 2.4 million messages arrived in order.

| Phase | Median completed k/s | Median virtual RX→consumer p99 | Median scheduled p99 |
| --- | ---: | ---: | ---: |
| Before | 400 | 17.97 µs | 0.157 ms |
| Compression (deflate) | 319 | 19.76 µs | 78.12 ms |
| First 8 MiB PUT (curl2) | 400 | 18.49 µs | 4.79 ms |
| After verification | 400 | 18.35 µs | 0.158 ms |

This is a contention stress case. CPU 0 also generates traffic, so delays before packet arrival include missed sender slots. The original four-CPU placement separates PMD and compression but shares QFeeder and compression. Sustained safety during uploads remains unproven.

[Placement.tsv](Placement.tsv) compares 133 interleaved, successful four-stream replays on the same VM. The local PMD and TLS sender ran on CPU 0, QFeeder on 2 and receivers on 1 alone or 1 and 3. Compression ran continuously on the specified CPU. A separate process drove ZipWriter at level 9 on the first depth TSV messages through 1 MiB, assembled as a JSON array (1,049,177 input bytes, 230,859 ZIP bytes, member sample.json). CPU −1 denotes no compression. The timing windows use the same 768 batches and 3,072 verified Pongs as the scheduler test. The wait column starts just before publication. The q column measures virtual RX through QFeeder. MB/s includes completing the last ZIP after the test. It measures input bytes.

| Four clients all on CPU 1 | Repeats | Median q p99 with ZIP on QFeeder CPU 2 → CPU 3 | Median peak SRB bytes | Median ZIP MB/s |
| --- | ---: | ---: | ---: | ---: |
| 2/48/4/24 every 500 µs | 9 | 4.11 → 0.217 ms | 56,640 → 11,712 | 3.10 → 5.21 |
| 27/10/25/12 every 317 µs | 7 | 9.39 → 0.827 ms | 82,080 → 6,417 | 3.48 → 5.22 |
| 64 each unpaced | 7 | 8.97 → 0.390 ms | 255,712 → 38,380 | 3.62 → 5.24 |

Unpaced throughput improved from 0.989 to 1.124 Mmsg/s. Moving ZIP to a CPU already running two clients harmed RX (500 µs workload, 9.76 ms p99). Concentrating all clients on one CPU also increased maximum timer gaps. The new optional QFeeder pin separates it where a spare logical CPU exists. None of these measurements demonstrates throughput on eight vCPUs.

**Collector and B2 integration.** ZipPipelineTest routes four synthetic WSS through the actual ingress workers, QFeeder, queues, collector, compression and final drain. It reopens all ZIPs, checking the member name, CRC, symbol, ID, payload, E and RX timestamp unit for 59,904 events. Batches 2/48/4/24 arrive every 3 ms. No cloud credentials or external connections are used by CTest.

A separate isolated StageProbe export on 7363046 plus this test ran 768 batches every 8 ms. Its collector used private B2 settings, system trust and the primary IPv4. The test client used a unique test prefix on the object keys and retrieved each PUT immediately, verifying bytes against the input ZIP. At least one GET completed while all four streams were receiving. All eight objects (638,625 bytes), 16 HTTP 200 responses, 3,072 Pongs and 59,904 ordered records matched. [ArchiveAudit](../ArchiveAudit.py) reconciled every rounded archive stamp with the SRB trace, without ambiguities. [Pipeline.tsv](Pipeline.tsv) includes b2-archive. Virtual RX→SRB and RX→QFeeder p99 were 57 and 950 µs. The synthetic E is an ID. No snapshots were requested in this test. The prior 14 verified synthetic objects plus these 8 total 132,651,697 bytes, retained for owner cleanup. Live Binance trials used separate concurrent upload tests.

## Pressure and restart evidence

* The stream replay with an SRB prefilled by 950,000 bytes reached a real TCP Zero Window after 264 writes of 8,096-byte payloads in a recorded run, up from 135. Reopening preserved payload order. The unreleased case explicitly failed without overwriting the padding. Under pressure the previous code missed the Ping deadline. A held-plaintext buffer now allows continued control processing within its finite headroom.
* Many tiny TCP segments could exhaust all 4,096 pbufs while the receiver still advertised credit. An initial 96-byte message test failed by send 4,224. At half occupancy the worker now stores incoming contiguous data in a bounded byte ring, preserves each byte's availability stamp and returns TCP credit only on BIO read. Two 8,000-packet passes including reordering and a wrap peaked at 2,049 pbufs and 714,240 buffered bytes. This costs 9 MiB of reserved address space per client. The normal path retains the pbuf.
* A partial drain of held plaintext previously left an unusable prefix and blocked Pong for over 1 s. The new accounting reclaims each consumed record immediately with an additional 1 MiB of reserved linear storage. Live held data is limited to 1 MiB. The regression checked 13 Pongs while repeatedly freeing a quarter of the SRB. Partial drain, shutdown pressure and small-segment tests each passed 30 consecutive Release runs.
* One burst test delivered 98,304 messages and 1,024 Pongs. Four colliding connections delivered 49,152 each and 3,072 Pongs in total. ACK and timer progress was checked. Synthetic loss, out-of-order delivery, corrupted checksums, WS/TLS fragmentation, truncation, invalid controls, untrusted chains and wrong hosts were tested offline. A reset in the same receive batch previously discarded 151 complete messages. Buffered authenticated messages now drain before reporting the reset.
* A 20 ms blocked TX path with 768 repeated packets used to fail. Keeping 64 slots free before the next worker burst passed 40 repetitions. Raising link capacity from 2,048 to 4,096 costs about 3 MiB per active link and absorbed a full physical RX ring. With all slots occupied, the 4,097th packet was explicitly counted and left unacknowledged. Actual TCP retransmission closed the gap in ten tests. Prolonged pressure triggers termination after the 100 ms limit. Buffer depletion cannot be lossless indefinitely.
* When the downstream budget was artificially constrained, 32,256 of 35,840 messages had drained before failure. A bounded shutdown allowance recovered all pending messages in 30 Release and 8 Debug repetitions. Shutdown can still lose unsaved work on a persistent storage failure, a process crash or a hard deadline. The queue budget tracks charged payloads through saving. It excludes allocator overhead, ZIP workspace, TLS and packet buffers.
* A 512-rotation offline run exercised 513 connections and 1,024 Pongs. [Depth recovery](../../../MAP.md#rotation-recovery-and-exceptional-paths) checks the [Spot](https://github.com/binance/binance-spot-api-docs/blob/master/web-socket-streams.md#how-to-manage-a-local-order-book-correctly) and [USD-M](https://developers.binance.com/docs/derivatives/usds-margined-futures/websocket-market-streams/How-to-manage-a-local-order-book-correctly) bridge conditions. A snapshot cannot restore interrupted trades.

In three temporary BTCUSDT trials a test-only trigger called the registered reset handler 12 s into reception. The real PMD returned success from rte_eth_dev_reset, systemd restarted the process once and all four lanes resumed with new REST bridges. This tests the recovery path without inducing a physical device fault. Missing trade IDs were calculated across the two sets of archives.

| Trial | Trigger to reset | RX gap range across lanes | Missing Spot / USD-M trade IDs | Saved before + after |
| --- | ---: | ---: | ---: | ---: |
| 6c33314 | 2,203 ms | 6.43–7.42 s | 398 / 315 | 987 + 2,023 |
| 959bb77 | 40 ms | 2.35–2.91 s | 127 / 193 | 2,400 + 1,390 |
| bd8d184 | 47 ms | 2.25–2.64 s | 5 / 76 | 1,238 + 1,661 |

Skipping graceful TX on a failed port removed the peer timeout. The restart delay fell from 3 to 1 s. The final trigger to all lanes receiving took 2.49 s. The middle run lost six published records to an explicitly reported same-second filename collision at shutdown. A deterministic regression reproduced it. Waiting for a fresh archive second only for pending final data preserved all 2,899 publications in the last run, including a stop 125 ms after a periodic drain. The number of missing trade IDs depends on activity during each outage.

Running `ArchiveAudit.py --require-bridges` on both sides of bd8d184 separately passed Spot and USD-M. The combined directory reported all four bridges and still failed with missing trade counts 5 and 76. The same strict checks passed final-live, final-shared and final-stock.

### Session lifetime

[Soak.tsv](Soak.tsv) records two local four-lane runs through net_ring, lwIP, OpenSSL, the worker processes, SRBs, QFeeder and the queue admission predicates. Synthetic packet timestamps and a peer that waits for consumption make this a lifecycle check. Each exercised one early disconnect, a failed first attempt on the new CID, then all four serialized switches on a shared RX queue. The 23 h run delivered 6,305,132 ordered messages and 15,769 Pongs. The 20 h run delivered 5,284,345 messages and 13,218 Pongs. Both exited successfully with sent counts equal to received counts. The extra 4 and 5 publications are from overlapping connections.

These earlier revisions ran concurrently at low priority. Their maximum timer gaps were 470 and 710 ms. During the first run a test rebuild replaced its trust file. A brief debugger attach recovered the original fixture's public certificate from the running test and restored its trust file before rotation. The second run froze the certificate at startup. Neither ran a full live Binance day or used the final pressure changes.

## Reproduction and limits

Use the [build and launch instructions](../../../README.md). To reproduce the baseline, export e5e39f9 into a separate directory with `git archive` and build its original Release loopback benchmarks there. The paired experiment isolated one throughput pass of the historical EndToEndBenchmark with the same CPU mapping. No kernel transport is linked into the sink. Record the compiler, local topology and load. Do not benchmark alongside builds or unrelated tests.

```bash
out="$PWD/build/dpdk/release"
"$out/EndToEndBenchmark" validate depth 10
"$out/EndToEndBenchmark" compare trade 100
"$out/EndToEndBenchmark" adaptive trade 45 5500000
"$out/EndToEndBenchmark" immediate depth 50 450000
"$out/RotationTest" burst
"$out/RotationTest" burst 257 2 48 4 24
"$out/RotationTest" 82800
python3 -B test/benchmark/StageProbe.py instrument build/dpdk/probe
```

Build the probe export in isolation with its own build directory and the same toolchain. For driver sampling first run `python3 -B test/benchmark/EnaProbe.py build/dpdk/downloads/dpdk.tar.xz build/dpdk/probe` and build that separate DPDK tree. For stage replay run an adaptive test with 10 repeats from a new directory, then `python3 -B test/benchmark/StageProbe.py report DIRECTORY 10000`. For live measurements omit the warmup and run `python3 -B test/benchmark/ArchiveAudit.py ARCHIVES --trace DIRECTORY`. Each probe is capped at 262,144 rows per array and fails on overflow. Never use an instrumented build for archival service. `sudo python3 -IS test/benchmark/ClockAudit.py /dev/ptp0 --samples 40` reads the primary clock without adjusting it.

At 7363046 plus ZipPipelineTest all 40 non-benchmark CTests passed in Release (34.45 s), Debug (37.94 s) and a separate Intel ASan+UBSan build (54.12 s). A separate strace of the local rotation test observed ten worker execs, CPU affinity and privilege drops, and no kernel network calls in these workers. A fresh source export of 7ffeeeb passed its 36 tests in Release with the pinned dependency cache. This did not exercise installation on an empty AMI, safe group binding, production confirmation, a spontaneous ENA watchdog event, external line-rate loss, per-packet hardware TX time, a day-long live session, direct archival of live Binance events to B2 in the privileged device trial or multi-day disk or credential failures. A privileged trial can leave the kernel tainted until reboot even after full driver, routing, hugepage and VFIO rollback.
