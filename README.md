# Unhuman Binance Data Processor

**Binance market data. Native C++. Built for archiving.**

`C++26` · `Intel oneAPI` · `CMake` · `Windows x64`

6 950 000

> Configured WebSocket streams feed byte rings, Python-compatible TQ/DDQ filters and periodic JSON/ZIP archiving, with optional snapshots and Backblaze uploads.
> Module responsibilities, runtime contracts and verification limits are in [MAP.md](MAP.md).

[Quick start](#quick-start) · [Offline tests](#offline-tests) · [Configuration](#configuration) · [Screenshots](#screenshots)

## Quick start

### Requirements

- Windows x64.
- Intel oneAPI DPC++/C++ compiler (`icx-cl`).
- Visual Studio C++ build tools and Windows SDK.
- CMake and Intel compiler versions that support the requested C++26 mode; verified with **CMake 4.1.2** and **Intel oneAPI 2025.3.1**. Ninja is required.
- Initial configuration downloads hash-pinned curl, zlib and simdjson sources. TLS uses Windows Schannel.

Use a terminal initialized for both **Intel oneAPI and MSVC x64**, with `cmake`, `ninja` and `icx-cl` available on `PATH`.

### Build

From the repository root:

```powershell
$env:CC = "icx-cl"
$env:CXX = "icx-cl"
cmake -S . -B build/cli -G "Ninja Multi-Config"
cmake --build build/cli --config Debug
cmake --build build/cli --config Release
```

One executable target, two build variants. CLion uses the shared `Debug` and `Release` profiles with the `Intel C++` toolchain:

| Variant | Purpose | Main flags |
| --- | --- | --- |
| Debug | Development and debugging, with PDB symbols | `/Od /Zi` |
| Release | Optimized build for the compilation host | `/O3 /QxHost` |

Both variants use `/fp:precise` and `/Qopt-streaming-stores:never`.
Target options are defined in [CMakeLists.txt](CMakeLists.txt).

### Run

The shared CLion application configuration selects Release and runs from `bin/`. For a manual launch, use that same working directory so the default `../dump/` path resolves to this repository's output directory:

```powershell
Push-Location bin
try {
    & ../build/cli/Release/UnhumanBinanceDataProcessor.exe winCfg.json
} finally {
    Pop-Location
}
```

## Offline tests

The available tests and benchmarks need no Binance/B2 credentials. The legacy runtime/integration block is currently skipped. Enable the available targets in both variants:

```powershell
$env:CC = "icx-cl"
$env:CXX = "icx-cl"
cmake -S . -B build/cli -G "Ninja Multi-Config" -DBUILD_TESTING=ON
cmake --build build/cli --config Debug
ctest --test-dir build/cli -C Debug --output-on-failure --no-tests=error
cmake --build build/cli --config Release
ctest --test-dir build/cli -C Release --output-on-failure --no-tests=error
```

CTest runs URLFactory, registered queue cases, the manual SRB test and both benchmarks. Run TradeQueueTest and DepthQueueTest without arguments for all 17 and 26 cases: the current CMake registration misses multiline declarations. Assertions remain enabled in Release. ClientBenchmark uses a 4 GiB ring plus prepared messages and needs substantial RAM; use a CTest name filter to select individual suites. Runtime and persistence integration tests are not currently available; see [MAP.md](MAP.md#build-and-verification).

## Configuration

Pass the JSON configuration path as the single required argument on Windows and Linux. Relative paths resolve against the working directory; quote paths containing spaces. Missing or extra arguments print usage and return exit code 1. The shared CLion Release configuration runs from `bin/` with `winCfg.json` as its program argument. Edit [bin/winCfg.json](bin/winCfg.json) to change settings without rebuilding. The output path also resolves against the working directory.

Backblaze settings come from the configured `blobConnParamsEnv` or the process variables `BACKBLAZE_ACCESS_KEY_ID`, `BACKBLAZE_SECRET_ACCESS_KEY`, `BACKBLAZE_ENDPOINT_URL` and `BACKBLAZE_BUCKET_NAME`. Relative `blobConnParamsEnv` paths resolve against the JSON directory. Both sCfg.downstreamCpu and the six-entry sCfg.ingressCpus array are required in JSON. Use bin/winCfg.json for Windows or bin/LinuxCfg.json for Linux.

Linux invocation after building:

```bash
./UnhumanBinanceDataProcessor /path/to/LinuxCfg.json
```

Configuration keeps the Python field names, converted to camelCase:

The JSON settings section is named `sCfg` (case-sensitive); its C++ counterpart is `cfg.sCfg`. The former JSON key `runtime` is no longer read. Memory capacity, timeouts and CPU assignments are required; other omitted settings retain their defaults.

```cpp
#include "enums/DataSinkCfg.hpp"

const DataSinkCfg cfg{
    .instruments = {
        .spot = {
            .pairs = {"BTCUSDT", "ETHUSDT"},
            .streamTypes = {StreamType::DifferenceDepthStream, StreamType::TradeStream}
        },
        .usdMFutures = {
            .pairs = {"BTCUSDT"},
            .streamTypes = {StreamType::DifferenceDepthStream, StreamType::TradeStream}
        },
        .coinMFutures = {
            .pairs = {"BTCUSD_PERP"},
            .streamTypes = {StreamType::TradeStream}
        }
    },
    .time = {
        .fileDurationSeconds = 180,
        .snapshotIntervalSeconds = 180,
        .wsLifetimeSeconds = 60 * 60 * 6
    },
    .saveTarget = SaveTargetEnum::Json,
    .sCfg = {
        .savePath = "../dump/",
        .showLogo = true,
        .srbCapacityBytes = 16777216,
        .connTimeOutS = 15,
        .uploadRetryIntervalS = 5,
        .emergencyRetryIntervalS = 3600,
        .downstreamCpu = 10,
        .cliCpus = {14, 0, 12, 6, 2, 4}
    }
};
```

`InstrumentMatrix` stores pairs and streamTypes together inside each market. Omitting streamTypes selects both Depth and Trade; an empty list disables the market. `TimeCfg` uses seconds.

For Spot trades only, use the following instruments object; omit the other markets:

```json
"instruments": {
  "spot": {
    "pairs": ["btcusdt", "ethusdt"],
    "streamTypes": ["Trade"]
  }
}
```

This creates one SRB, one TradeQueue and one client/controller pair. Add "Depth" to streamTypes for depth data. Empty pairs or streamTypes disable that market. Legacy arrays of pairs select both streams. Snapshots require sCfg.snapshots and a selected Depth stream; Trade-only markets receive no snapshots.
`BlobConnParams` holds optional Backblaze connection fields, and `AssetParams` identifies a market, stream, pair list and optional date.
Configuration validation, directory creation and environment loading are implemented. The application reads [bin/winCfg.json](bin/winCfg.json) when that path is supplied. Ctrl+C drains pending work; cloud work can remain in the local spool for restart.

## Screenshots

![Binance Unfazed — screenshot 1](https://github.com/user-attachments/assets/a90a5dfc-88c9-4625-8c7e-5456468b6a41)

![Binance Unfazed — screenshot 2](https://github.com/user-attachments/assets/afe41fee-8f34-4493-aabb-be7d6e8f25e7)

![Binance Data Processor — screenshot 1](https://github.com/user-attachments/assets/a9461c8d-b5a7-43de-b1cc-96ef5df72f40)

![Binance Data Processor — screenshot 2](https://github.com/user-attachments/assets/93a9cece-21fd-406c-8555-fbb774188265)

![Binance Data Processor — screenshot 3](https://github.com/user-attachments/assets/5917b44c-e545-46f5-b5d0-3b3f5d322bb2)

![Binance Archiver — screenshot](https://github.com/DanielLasota/Binance-Archiver/assets/127039319/b400f859-60ef-4995-936d-d68ecab82ddf)
