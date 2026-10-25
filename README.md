# Unhuman Binance Data Processor

**Binance market data. Native C++. Built for listening and archiving.**

`C++26` · `Intel oneAPI` · `CMake` · `Windows x64`

6 950 000

> **Early development:** the build, configuration types, URL factory, ASCII logo and facade outlines are ready.
> Market data ingestion, queues and persistence are the next implementation stages.

[Quick start](#quick-start) · [Offline tests](#offline-tests) · [Configuration](#configuration) · [Screenshots](#screenshots)

## Quick start

### Requirements

- Windows x64.
- Intel oneAPI DPC++/C++ compiler (`icx-cl`).
- Visual Studio C++ build tools and Windows SDK.
- CMake and Intel compiler versions that support the requested C++26 mode; verified with **CMake 4.1.2** and **Intel oneAPI 2025.3.1**. Ninja is required.

Use a terminal initialized for both **Intel oneAPI and MSVC x64**, with `cmake`, `ninja` and `icx-cl` available on `PATH`.

### Build

From the repository root:

```powershell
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

Run from `bin/` so the default `../dump/` path resolves to this repository's output directory:

```powershell
Push-Location bin
try {
    & ../build/cli/Debug/UnhumanBinanceDataProcessor.exe
} finally {
    Pop-Location
}
```

## Offline tests

Enable the optional regression test target and run it in both build variants:

```powershell
$env:CXX = "icx-cl"
cmake -S . -B build/cli -G "Ninja Multi-Config" -DBUILD_TESTING=ON
cmake --build build/cli --config Debug
ctest --test-dir build/cli -C Debug --output-on-failure --no-tests=error
cmake --build build/cli --config Release
ctest --test-dir build/cli -C Release --output-on-failure --no-tests=error
```

The test uses nine plain assertions for URLFactory: stream and snapshot URLs for three markets, a custom snapshot limit and an empty pair list. It requires no network connection, Python installation or fixtures. Assertions remain enabled in Release builds.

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
    .savePath = "../dump/",
    .showLogo = true
};
```

`InstrumentMatrix` stores three lists of pairs. `TimeCfg` uses seconds.
`BlobConnParams` holds optional Backblaze connection fields, and `AssetParams` identifies a market, stream, pair list and optional date.
These are data structures at this stage: environment loading, validation and storage behavior are not implemented yet.

## Screenshots

![Binance Unfazed — screenshot 1](https://github.com/user-attachments/assets/a90a5dfc-88c9-4625-8c7e-5456468b6a41)

![Binance Unfazed — screenshot 2](https://github.com/user-attachments/assets/afe41fee-8f34-4493-aabb-be7d6e8f25e7)

![Binance Data Processor — screenshot 1](https://github.com/user-attachments/assets/a9461c8d-b5a7-43de-b1cc-96ef5df72f40)

![Binance Data Processor — screenshot 2](https://github.com/user-attachments/assets/93a9cece-21fd-406c-8555-fbb774188265)

![Binance Data Processor — screenshot 3](https://github.com/user-attachments/assets/5917b44c-e545-46f5-b5d0-3b3f5d322bb2)

![Binance Archiver — screenshot](https://github.com/DanielLasota/Binance-Archiver/assets/127039319/b400f859-60ef-4995-936d-d68ecab82ddf)
