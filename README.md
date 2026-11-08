# Unhuman Binance Data Processor

**Binance market data. Native C++. Built for listening and archiving.**

`C++26` · `Intel oneAPI` · `CMake` · `Windows x64`

6 950 000

> The v0.2 FIXED-7 pipeline is implemented: six WebSocket owners, SPSC channels, Python-compatible TQ/DDQ predicates, streaming JSON/ZIP64, snapshots and bounded Backblaze upload.
> Runtime contracts and verification limits are in [IMPLEMENTATION.md](IMPLEMENTATION.md).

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
The rationale and compiler references are in [PROJECT_STATE.md](PROJECT_STATE.md#optimization-flags).

### Run

The shared CLion application configuration selects Release and runs from `bin/`. For a manual launch, use that same working directory so the default `../dump/` path resolves to this repository's output directory:

```powershell
Push-Location bin
try {
    & ../build/cli/Release/UnhumanBinanceDataProcessor.exe
} finally {
    Pop-Location
}
```

## Offline tests

Tests require Python 3 and an OpenSSL executable for the local TLS fixture. They use loopback servers and need no Binance/B2 credentials. Enable them in both variants:

```powershell
$env:CC = "icx-cl"
$env:CXX = "icx-cl"
cmake -S . -B build/cli -G "Ninja Multi-Config" -DBUILD_TESTING=ON
cmake --build build/cli --config Debug
ctest --test-dir build/cli -C Debug --output-on-failure --no-tests=error
cmake --build build/cli --config Release
ctest --test-dir build/cli -C Release --output-on-failure --no-tests=error
```

CTest runs URLFactory assertions, SPSC/runtime checks and local WSS/JSON/ZIP/S3 integration. Assertions remain enabled in Release. No TQ/DDQ tests were added for this implementation stage.

## Configuration

Configuration keeps the Python field names, converted to camelCase:

```cpp
#include "enums/DataSinkCfg.hpp"

const DataSinkCfg cfg{
    .instruments = {
        .spot = {"BTCUSDT", "ETHUSDT"},
        .usdMFutures = {"BTCUSDT"},
        .coinMFutures = {"BTCUSD_PERP"}
    },
    .time = {
        .fileDurationSeconds = 180,
        .snapshotIntervalSeconds = 180,
        .wsLifetimeSeconds = 60 * 60 * 6
    },
    .saveTarget = SaveTargetEnum::Json,
    .runtimeCfg = {
        .savePath = "../dump/",
        .showLogo = true
    }
};
```

`InstrumentMatrix` stores pair lists and optional per-market streamTypes selections. `TimeCfg` uses seconds.

For Spot trades only, use the following instruments object; omit the other markets:

```json
"instruments": {
  "spot": {
    "pairs": ["btcusdt", "ethusdt"],
    "streamTypes": ["Trade"]
  }
}
```

This creates one SRB, one TradeQueue and one client/controller pair. Add "Depth" to streamTypes for depth data. Empty pairs or streamTypes disable that market. Legacy arrays of pairs select both streams. Snapshots require runtime.snapshots and a selected Depth stream; Trade-only markets receive no snapshots.
`BlobConnParams` holds optional Backblaze connection fields, and `AssetParams` identifies a market, stream, pair list and optional date.
Configuration validation, directory creation and environment loading are implemented. The runnable JSON example is [bin/Config.example.json](bin/Config.example.json). Ctrl+C drains pending ingress/archive work; cloud work can remain in the local spool for restart. `--run-for 30` limits a run, and `--check-config` validates without starting workers.

## Screenshots

![Binance Unfazed — screenshot 1](https://github.com/user-attachments/assets/a90a5dfc-88c9-4625-8c7e-5456468b6a41)

![Binance Unfazed — screenshot 2](https://github.com/user-attachments/assets/afe41fee-8f34-4493-aabb-be7d6e8f25e7)

![Binance Data Processor — screenshot 1](https://github.com/user-attachments/assets/a9461c8d-b5a7-43de-b1cc-96ef5df72f40)

![Binance Data Processor — screenshot 2](https://github.com/user-attachments/assets/93a9cece-21fd-406c-8555-fbb774188265)

![Binance Data Processor — screenshot 3](https://github.com/user-attachments/assets/5917b44c-e545-46f5-b5d0-3b3f5d322bb2)

![Binance Archiver — screenshot](https://github.com/DanielLasota/Binance-Archiver/assets/127039319/b400f859-60ef-4995-936d-d68ecab82ddf)
