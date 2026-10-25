# Project map

Rules: [AGENTS.md](AGENTS.md). Progress and validation: [PROJECT_STATE.md](PROJECT_STATE.md).
Python source: `C:\Users\daniel\PycharmProjects\Binance-Data-Processor\binance_data_processor`.

## Structure

| Path | Purpose / Python counterpart |
| --- | --- |
| `README.md` | Public overview, quick start, configuration example and navigation |
| `.gitignore` | Build output, local IDE state, data, logs and environment files; shared CMake settings and `.run/` remain versioned |
| `.gitattributes` | LF text normalization, CRLF Windows command scripts, binary asset preservation |
| `.clang-format` | Python-inspired layout refined by the user's C++ examples: two spaces, attached braces, vertical parameters and preserved include order |
| `CMakeLists.txt` | Application target, optional URLFactory test and Intel Debug/Release build settings |
| `.idea/cmake.xml` | Enabled Debug and Release CLion profiles, both using the existing Intel C++ toolchain |
| `.idea/misc.xml` | Identifies the repository root as a CMake project |
| `.run/UnhumanBinanceDataProcessor.run.xml` | One CLion run configuration, working directory `bin/` |
| `bin/Main.cpp` | Current minimal entry point; intended counterpart of `bin/main_data_sink.py` |
| `enums/` | Enums and configuration structs, following Python's `enums/` directory |
| `core/URLFactory.hpp`, `core/URLFactory.cpp` | REST snapshot and combined WebSocket URL construction; Python `core/url_factory.py` |
| `core/Logo.hpp` | `binanceArchiverLogo`, the ASCII banner from Python `core/logo.py` |
| `core/` | Future client, SRB/SPSC queues, collector and archiver alongside existing helpers |
| `data_sink/DataSinkFacade.hpp` | Declaration-only `BinanceDataSink`; Python `data_sink/data_sink_facade.py` |
| `data_listener/DataListenerFacade.hpp` | Declaration-only `BinanceDataListener`; Python `listener/listener_facade.py` |
| `dump/` | Runtime output, ignored by Git |
| `test/URLFactoryTest.cpp` | Nine plain assertions for URLFactory only; no helpers, frameworks or fixtures |
| `utils/FileUtils.hpp`, `utils/FileUtils.cpp` | Archive filename generation; sink subset of Python `utils/file_utils.py` |

## Build configuration

The CLI uses ordinary CMake commands documented in README, with `CXX=icx-cl` during initial configuration.
Ninja Multi-Config writes to `build/cli`, with executables under `Debug/` and `Release/`.
There is no project preset file: CLion exposes only the two native profiles, as in the reference order book project.

CLion has two enabled shared profiles: `Debug` and `Release`.
They use Ninja and separate build directories: `build/clion-debug` and `build/clion-release`.
Both select the `Intel C++` toolchain and explicitly set the C++ compiler to `icx-cl`.
The separate directories prevent simultaneous IDE configuration from sharing one CMake cache.
The program's target and run configuration remain `UnhumanBinanceDataProcessor`, defaulting to Release.

`BUILD_TESTING` defaults to OFF. Enabling it adds `URLFactoryTest`, registered with CTest.
The application and tests share the same C++26, Debug/Release and optimization settings; tests additionally treat compiler warnings as errors.
Tests take no arguments and need no fixtures. `/UNDEBUG` keeps their assertions active in Release without changing the application's flags.

## Types and contracts

| C++ | Python | Current scope |
| --- | --- | --- |
| `Market.hpp` | `market_enum.py` | `Unknown=0`, `Spot=1`, `UsdMFutures=2`, `CoinMFutures=3`; codes from `M_STREAM_CODE` |
| `StreamType.hpp` | `stream_type_enum.py` | `Unknown=0`, `DifferenceDepthStream=1`, `TradeStream=2`, `DepthSnapshot=3`, `FinalDepthSnapshot=4`; codes from `ST_STREAM_CODE` |
| `AssetParams.hpp` | `asset_params.py` | `market`, `streamType`, `pairs`, optional `date` |
| `BlobConnParams.hpp` | `blob_conn_params.py` | Four optional Backblaze fields; no automatic environment loading |
| `TimeCfg.hpp` | `time_cfg.py` | `fileDurationSeconds=180`, `snapshotIntervalSeconds=180`, `wsLifetimeSeconds=21600` |
| `InstrumentMatrix.hpp` | `instruments_matrix.py` / `InstrumentsMatrix` | Lists `spot`, `usdMFutures`, `coinMFutures`; no duplicate `dict` or mutation methods |
| `DataSinkCfg.hpp` | `data_sink_cfg.py` | `instruments`, `time`, `saveTarget`, `blobConnParams`, `savePath`, `showLogo` |
| `SaveTargetEnum.hpp` | `save_target_enum.py` / `SaveTarget` | `Json`, `Zip`, `Backblaze`, `ListenOnlyForTestPurposes`; `toString` preserves Python values |
| `CmdRegEnum.hpp` | `cmd_reg_enum.py` / `CmdReg` | Seven commands; `toString` preserves Python values, including `OverrideConfigInterval` → `override_interval` |

`DataSinkCfg` contains `InstrumentMatrix`, `TimeCfg` and an optional `BlobConnParams`.
`AssetParams` uses `Market` and `StreamType`. All types are currently declared in headers.

`saveTarget` has type `SaveTargetEnum` and defaults to `SaveTargetEnum::Json`.
`toString` returns the original text as `std::string_view`; invalid enum values throw `std::invalid_argument`.
`SaveTargetEnum` and `CmdRegEnum` do not define a numeric transport protocol.
Commands are declarations only, without a CLI parser or executor.

`savePath="../dump/"` preserves the Python default and is relative to the working directory.
When launched from `bin/`, it points to the repository's `dump/`.

Empty lists in `InstrumentMatrix` mean no subscriptions for that market.
Optional fields distinguish missing values from empty strings.
`date` retains the source `DD-MM-YYYY` format; parsing and validation are not implemented.
Protocol strings such as `usd_m_futures` and `difference_depth_stream` do not change to PascalCase; serialization for market/stream types is not implemented.
`Market` and `StreamType` use explicit transport codes rather than Python's textual enum `.value`.

When changing configuration fields, check `bin/Main.cpp` and the source Python module.
When adding modules, update the target's source list in CMake.

## URL factory, logo and facade outlines

`getBaseOfBlobFileName(assetParameters)` is a free function used by the future archiver and snapshot service. It returns `binance_{stream_type}_{market}_{pair}_{DD-MM-YYYYTHH-MM-SSZ}`, without an extension, using current UTC time at second precision. Enum tokens and lowercase pairs match Python, including COIN-M underscores and `unknown` enum values. Exactly one non-empty pair is required; invalid enum values throw `std::invalid_argument`. Empty pair strings are rejected explicitly, unlike Python. Names generated within the same second for the same asset can coincide, matching Python.

CSV, scraper and data-quality helpers are not ported. Python's `prepare_dump_path_catalog` is only called by scraper configurations, so FileUtils does not create directories or open Explorer. Directory creation belongs to the future sink configuration/writer integration.

`URLFactory::getDifferenceDepthSnapshotUrl(ap, limit)` uses the first pair without changing its case.
Default snapshot limits match Python: Spot 5000, USD-M and COIN-M 1000.
An explicit positive limit is preserved; exceeding the source maximum emits a warning to stderr without clamping.
Empty/missing first pairs, non-positive limits and unsupported markets throw `std::invalid_argument`.
Unlike Python, invalid non-positive limits are rejected before generating a URL.

`URLFactory::getStreamUrl(ap)` joins lowercase symbols in input order with `/`.
It supports `TradeStream` (`@trade`) and `DifferenceDepthStream` (`@depth@100ms`).
Spot uses port 443 and appends `timeUnit=microsecond`; Futures retain their source endpoints without that parameter.
Empty lists, empty pair names, unsupported markets and unsupported stream types throw `std::invalid_argument`.
These checks replace malformed URLs that the Python helper could produce for invalid stream types or empty input.
The factory constructs strings only; it does not connect, validate symbol existence or implement HTTP/WebSocket clients.

`binanceArchiverLogo` is an `inline constexpr std::string_view` raw string.
The original ASCII art and line breaks are retained; trailing spaces on individual lines are removed.
Including the header does not print anything. Future facade implementations will decide when to display it.

`BinanceDataSink` declares its constructor, `run()` and `stop()`.
`BinanceDataListener` declares its constructor, `run()` and `shutdown()`.
Both outline ownership of `cfg`; observer APIs and service/thread ownership remain TODOs.
There are no method definitions, launch helpers or placeholder no-op implementations.
The headers can be included, but constructing/calling these facades requires future definitions at link time.
