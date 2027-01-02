# Unhuman Binance Data Processor

Linux x86-64 market data sink for two AWS ENA interfaces. The sink records raw Binance Spot and USD-M trades and 100 ms incremental depth. It writes Python-compatible JSON or ZIP archives locally or uploads ZIPs to Backblaze B2. There is no market data listener or kernel WebSocket transport.

[Runtime map](MAP.md) · [Measurements and production limits](test/benchmark/evidence/README.md) · [Configuration template](bin/LinuxCfg.json)

**Deployment gate.** All four streams have run on ENA with hardware RX timestamps. The default launch requires DMA isolation. The tested VM lacks an IOMMU group. [Continuous operation without IOMMU](#continuous-operation-without-iommu) requires explicit risk acceptance. The [short diagnostic](#temporary-no-iommu-diagnostic) always rolls back.

## Data path

```text
Secondary ENI (device 1, vfio-pci)
  ENA RX DMA → DPDK primary, busy polling up to four RX/TX queue pairs
    ├─ q0 preferred → Client 0  Spot trade   → SRB 0 A/B ┐
    ├─ q1 preferred → Client 1  Spot depth   → SRB 1 A/B │
    ├─ q2 preferred → Client 2  USD-M trade  → SRB 2 A/B ├→ QFeeder → TQ/DDQ → DataCollector
    └─ q3 preferred → Client 3  USD-M depth  → SRB 3 A/B ┘                         ↓
       each Client = one process, lwIP TCP ↔ OpenSSL BIO ↔ WebSocket        DataWriter / ZIP
       ACK, SACK, TLS and masked controls return through the same PMD              ↓
Primary ENI (device 0, ena) → Linux → SSH, DNS, time, REST snapshots, B2, monitoring
```

The PMD steers by the actual TCP tuple even when RSS collides. Workers exchange packets with the primary through two bounded SPSC rings per connection. There is no TAP, TUN, KNI, local TCP proxy or kernel packet receiver. A rotation temporarily adds one process for a second connection on the opposite CID.

## New EC2 host

Use Amazon Linux 2023 with systemd-networkd, IMDSv2, Intel x86-64, the two existing ENIs and an unprivileged application account with sudo. Keep SSH, the default route, DNS, NTP and IMDS on device 0. Assign one private IPv4 per ENI. Device 1 needs a valid subnet gateway, outbound TCP 443 and a return path through the VPC. Confirm egress independently for that address. A public address on device 0 alone does not establish this. The scripts create no AWS resources.

Use an isolated VFIO group for device 1 whenever available. Both launch modes need a 2 MiB hugetlbfs at `/dev/hugepages`, ENA RX timestamp capability, sufficient NUMA-local memory and synchronized time. Verify these on the actual host. Consult the [ENA PMD guide](https://doc.dpdk.org/guides/nics/ena.html), [VFIO requirements](https://doc.dpdk.org/guides/linux_gsg/linux_drivers.html) and [AWS time synchronization guidance](https://docs.aws.amazon.com/AWSEC2/latest/UserGuide/configure-ec2-ntp.html).

Run the following from the repository root. Installation provisions system packages, Intel oneAPI 2025.3, CMake 4.1.2 and a local DPDK 26.11 build. CMake pins lwIP 2.2.1, curl, zlib and simdjson by digest. Release uses Intel C++26, `-O3 -xHost -fp-model=precise -qopt-streaming-stores=never`. Rebuild on the target CPU.

```bash
bash dpdk.sh install
bash dpdk.sh audit
bash dpdk.sh build Release
cfg="$HOME/.config/ubdp/LinuxDpdk.json"
```

Installation preserves existing settings. For a fresh four-stream file with the current ENIs and CPU placement, choose an unused path. The sample PCI addresses, MACs and IPs in the repository are placeholders. `init` reads the current route and both kernel ENAs. It never overwrites an existing configuration.

```bash
cfg="$HOME/.config/ubdp/LinuxFullDpdk.json"
bash dpdk.sh init "$cfg"
```

Edit the private JSON before binding. For an existing source JSON use `bash dpdk.sh init "$cfg" "$source"` in the same private directory so relative credential paths remain valid. Set `saveTarget` to `json`, `zip` or `backblaze`. For B2 use `"blobConnParamsEnv": "backblaze.env"` and a mode 0600 file alongside the JSON. Its variables are `BACKBLAZE_ACCESS_KEY_ID`, `BACKBLAZE_SECRET_ACCESS_KEY`, `BACKBLAZE_ENDPOINT_URL` and `BACKBLAZE_BUCKET_NAME`. Explicit endpoint/bucket fields in `blobConnParams` override file values. Unset values can fall back to the process environment. The systemd launch does not pass shell credentials to workers. Keep secrets out of Git and command arguments.

### Configuration and CPU placement

* `dpdk_nic` identifies the secondary by PCI BDF, MAC and IPv4, with prefix and gateway for lwIP. `non_dpdk_nic` identifies the kernel ENA by BDF, MAC and IPv4. Recreate the file after changes in attachment identity. Renaming a Linux device does not change this identity.
* `instruments.spot` and `instruments.usdMFutures` take pairs and `streamTypes` containing `Trade` and `Depth`. An array of pairs enables both. Set the instruments once at startup. Spot requests microseconds. USD-M uses milliseconds. An empty peer IP selects DNS at each connect. An IPv4 pin leaves TLS hostname and SNI unchanged.
* `sCfg.ingressCpus` retains six entries in the order Spot trade, USD-M trade, reserved, Spot depth, USD-M depth, reserved. Client IDs 0, 1, 2, 3 use indices 0, 3, 1, 4. `sCfg.dpdkCpu` runs the PMD. `sCfg.downstreamCpu` runs controllers, collection, snapshots and upload. Optional `sCfg.qFeederCpu` defaults to `downstreamCpu` and must differ from the PMD CPU. Check `lscpu -e` for shared physical cores. For four cores with SMT siblings 4–7 the template assigns Clients to 0–3, PMD to 4, downstream to 5 and QFeeder to 6. This still shares physical resources.
* Set positive `time.fileDurationSeconds`, `time.snapshotIntervalSeconds`, `time.wsLifetimeSeconds` and `sCfg.connTimeOutS`. The lifetime plus connection timeout must stay below 86,400 s. The template rotates after 82,800 s. Set `sCfg.uploadRetryIntervalS` and `sCfg.emergencyRetryIntervalS`. Keep `sCfg.snapshots` enabled for depth recovery. `sCfg.immediateAck` selects the ACK experiment. The default uses adaptive ACKs.
* `sCfg.savePath` and `caFile` are relative to the process working directory, normally `bin/`. Use absolute paths for a service. A configured CA file replaces system roots. Each SRB is fixed at 1 MiB. Duplicate settings and removed buffer controls are rejected.

### Production launch and rollback

```bash
bash dpdk.sh check "$cfg"
sudo bash dpdk.sh bind "$cfg"
bash dpdk.sh run "$cfg"
sudo bash dpdk.sh status
sudo journalctl -u unhuman-dpdk.service -n 100 --no-pager
sudo bash dpdk.sh confirm "$cfg"
```

Before unbinding, the script checks the real primary route, IMDS device numbers, both NIC identities, CPU mapping, active TCP sessions and source routing. The unprivileged `check` reports the default IOMMU gate separately. By default root verifies that the sole IOMMU group member is the chosen secondary PCI function and unsafe VFIO is disabled. It repeats the check after loading VFIO, after binding, on reuse, on launch and on confirmation.

A root-owned rollback copy and a **180 s** systemd timer precede any driver change. The script reserves 128 additional 2 MiB pages on the ENA node and grants access to the secondary VFIO group. It leaves the primary interface attached to Linux. Only confirm after checking the ENA report, four receiving PIDs, trusted clock, routes and SSH. Confirmation checks the binding mode, current systemd invocation, parent thread privileges, worker identities, capabilities and descriptors. Confirmation cancels the timer. The service is transient, with restart on failure after 1 s and a limit of four starts per 120 s. After confirmation the binding remains in place until rollback or reboot, even if the restart budget is exhausted. Repeat the checks and launch after reboot.

To stop and restore the machine at any time, including after confirmation, run the following.

```bash
sudo bash dpdk.sh rollback
ip -br address
ip route show table all
ip rule
bash dpdk.sh check "$cfg"
```

Rollback stops the service, clears the device override, reprobes ENA, restores the reserved pages when unchanged by another operator and unloads newly loaded VFIO modules if unused. It checks addresses, routes and source rules over four consecutive samples. On failure inspect `networkctl status`, the secondary PCI driver and the journal, then retry rollback. Preserve `/run/unhuman-dpdk` until rollback succeeds. If the checkout is unavailable, run `sudo bash /run/unhuman-dpdk/Rollback.sh rollback` while that copy exists.

### Continuous operation without IOMMU

Use this only on a dedicated VM whose operator accepts unisolated DMA. A faulty or compromised device or driver can corrupt the guest or read its memory, including B2 credentials. Restrict the B2 key to the intended bucket. The kernel flag is global and taint can persist until reboot. Use this mode only when VFIO is unloaded and the secondary lacks an IOMMU group. The flag must match at each step. A temporary trial cannot be promoted.

```bash
cfg="$HOME/.config/ubdp/LinuxFullDpdk.json"
mode=--accept-unsafe-noiommu
bash dpdk.sh check "$cfg"
sudo bash dpdk.sh bind "$cfg" "$mode"
bash dpdk.sh run "$cfg" "$mode"
sudo bash dpdk.sh status
sudo journalctl -u unhuman-dpdk.service -n 100 --no-pager
sudo bash dpdk.sh confirm "$cfg" "$mode"
```

No-IOMMU startup grants `CAP_SYS_RAWIO` for VFIO and `CAP_SYS_ADMIN` for [physical frame numbers](https://docs.kernel.org/admin-guide/mm/pagemap.html). After port initialization the primary clears capabilities across its threads using [libpsx](https://man7.org/linux/man-pages/man3/psx_syscall.3.html) 2.72 or later from `libcap-devel`. Only then do controllers, snapshots and spool recovery start. The primary retains its VFIO mappings and the VM remains exposed to DMA. Each service restart repeats initialization. Use `sudo bash dpdk.sh rollback` to stop collection, turn off unsafe VFIO and restore ENA. No boot setting changes.

### Temporary no-IOMMU diagnostic

Use a credential-free local JSON configuration on a dedicated test VM. The same DMA risk applies. The diagnostic refuses cloud output and confirmation.

```bash
umask 077
dir=$(mktemp -d)
jq --arg path "$dir/archives" '
  del(.blobConnParamsEnv,.blobConnParams) | .saveTarget="json" |
  .sCfg.savePath=$path | .sCfg.snapshots=true |
  .instruments.spot={pairs:["BTCUSDT"],streamTypes:["Trade","Depth"]} |
  .instruments.usdMFutures=.instruments.spot |
  .time.snapshotIntervalSeconds=600 | .time.wsLifetimeSeconds=18
' "$cfg" > "$dir/trial.json"
bash dpdk.sh check "$dir/trial.json"
bash dpdk.sh trial "$dir/trial.json" --temporary-unsafe-noiommu
python3 -B test/benchmark/ArchiveAudit.py "$dir/archives" --require-bridges
```

The audit reads ordinary JSON and single-member ZIPs in place. Use `--require-bridges` when checking snapshot recovery. Each continuous depth interval needs at least one saved snapshot covered by a diff. A new bridge never excuses a gap in the archives. Inspect a combined directory across restarts and check the pre- and post-restart directories individually.

A trial runs for 35 s, retains the independent rollback timer and rolls back on exit. Verify four distinct receiving lanes, CID changes, port/queue counts and archive sequence checks. A quiet symbol can prevent cutover during a short trial. The marked no-IOMMU switch is never inferred from missing hardware.

## Offline tests and measurements

```bash
bash dpdk.sh build Debug
bash dpdk.sh build Release
export PATH="$HOME/.local/share/ubdp-build-tools/bin:$PATH"
export LD_LIBRARY_PATH="$PWD/build/dpdk/install/lib:/opt/intel/oneapi/compiler/2025.3/lib"
ctest --test-dir build/dpdk/release -E 'Benchmark$' --output-on-failure
build/dpdk/release/EndToEndBenchmark validate trade 10
build/dpdk/release/EndToEndBenchmark adaptive depth 30 500000
```

The offline tests require CPUs 0–3, local loopback HTTPS and a writable working directory. They use DPDK net_ring, lwIP and a local TLS peer. Synthetic timestamps are confined to the fixture. The worker still runs as a separate process. No Binance load generator is provided. Set [benchmark CPU placement](test/benchmark/BenchmarkCpus.json) against the physical topology. The measured pipeline, replay workloads, pressure limits and remaining production gates are in the [evidence report](test/benchmark/evidence/README.md).

### SRB benchmark

The SRB producer runs on `client_cpu` and the concurrent consumer on `receiver_cpu`.
Trade and depth each replay 10,000 captured USD-M payloads with original nanosecond receive timestamps.
The TSVs preserve source order and the original 100 records. The additional 9,900 are sampled at the midpoints
of equal row intervals among the remaining records in the first trade capture and the first five depth captures
(CID A, November 30, 2026). The benchmark loads the fixtures before timing and replays them at saturation.

The 1 MiB ring gets three warmups and fifteen measured runs
of one million completed messages per stream. The barrier records T0 before releasing the two pinned threads.
The producer records T1 after the final successful put. The consumer records T2 after the final get into a reused
string. The text report shows T1 and T2 relative to T0 from the run with median SPSC throughput.

| Metric | Measurement |
| --- | --- |
| Producer elapsed / msg | (T1 - T0) / completed messages, including retries. |
| SPSC throughput and payload throughput | Completed messages or payload bytes divided by (T2 - T0). |
| Failed put attempts | Failed attempts / all put attempts in the median-throughput run. A full ring retries the same message. |
| Maximum sustained throughput | Highest completed messages/s over one whole measured run. |
| Producer latency p50, p99, p99.9 | A separate run times the successful put for every seventh message on the producer. The 142,858 samples include the timestamp probe cost. The report shows its empty-pair median for reference. |
| Producer cycles/put | A separate run reads the producer thread cycle counter twice around the uninstrumented publication loop. Dividing by completed messages includes time spent executing retries. An unavailable counter is reported explicitly. |

The latency probe brackets a local call with fenced TSC reads and calibrates TSC ticks to steady-clock nanoseconds
on the pinned producer. Percentiles use nearest ranks. Linux uses the per-thread hardware CPU cycles event (user mode).
[Linux perf events](https://man7.org/linux/man-pages/man2/perf_event_open.2.html)

The single-threaded `SrbSimpleBenchmark` replays the same TSVs and run counts on `client_cpu`.
It packs whole records, including SRB metadata, into batches of up to 75% of ring capacity. Only the put loop
is timed. The same thread drains each batch afterwards. Rate and mean time per message use the median summed
put time. A rejected put fails the run, so every valid run has zero failed attempts.

## Screenshots

![Binance Unfazed — screenshot 1](https://github.com/user-attachments/assets/a90a5dfc-88c9-4625-8c7e-5456468b6a41)

![Binance Unfazed — screenshot 2](https://github.com/user-attachments/assets/afe41fee-8f34-4493-aabb-be7d6e8f25e7)

![Binance Data Processor — screenshot 1](https://github.com/user-attachments/assets/a9461c8d-b5a7-43de-b1cc-96ef5df72f40)

![Binance Data Processor — screenshot 2](https://github.com/user-attachments/assets/93a9cece-21fd-406c-8555-fbb774188265)

![Binance Data Processor — screenshot 3](https://github.com/user-attachments/assets/5917b44c-e545-46f5-b5d0-3b3f5d322bb2)

![Binance Archiver — screenshot](https://github.com/DanielLasota/Binance-Archiver/assets/127039319/b400f859-60ef-4995-936d-d68ecab82ddf)
