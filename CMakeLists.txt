cmake_minimum_required(VERSION 3.30)
project(UnhumanBinanceDataProcessor LANGUAGES C CXX)

# -----------------------------------------------------------------------------
# Toolchain and build configurations
# -----------------------------------------------------------------------------
if(NOT CMAKE_C_COMPILER_ID STREQUAL "IntelLLVM"
        OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "IntelLLVM")
    message(FATAL_ERROR "Use the Intel oneAPI compiler.")
endif()

get_property(is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(is_multi_config)
    set(CMAKE_CONFIGURATION_TYPES "Debug;Release" CACHE STRING "Build configurations" FORCE)
elseif(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build configuration" FORCE)
endif()

option(BUILD_TESTING "Build offline regression tests" OFF)

find_package(Threads REQUIRED)
include(cmake/Dependencies.cmake)

# Only our targets (defined below) inherit these defaults.
set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# -----------------------------------------------------------------------------
# Shared compilation options
# -----------------------------------------------------------------------------
add_library(ubdp_options INTERFACE)

target_include_directories(ubdp_options INTERFACE "${PROJECT_SOURCE_DIR}")
target_compile_definitions(ubdp_options INTERFACE
        _CRT_SECURE_NO_WARNINGS
        NOMINMAX
)

if(WIN32)
    target_compile_options(ubdp_options INTERFACE
            /W4 /EHsc /fp:precise /Qopt-streaming-stores:never
            "$<$<CONFIG:Debug>:/Od>"
            "$<$<CONFIG:Debug>:/Zi>"
            "$<$<CONFIG:Release>:/O3>"
            "$<$<CONFIG:Release>:/QxHost>"
    )
    target_link_options(ubdp_options INTERFACE
            "$<$<CONFIG:Debug>:/DEBUG>"
    )
    set(UBDP_PLATFORM_LIBS bcrypt ws2_32)
else()
    target_compile_options(ubdp_options INTERFACE
            -Wall -Wextra -fp-model=precise -qopt-streaming-stores=never
            "$<$<CONFIG:Debug>:-O0>"
            "$<$<CONFIG:Debug>:-g>"
            "$<$<CONFIG:Release>:-O3>"
            "$<$<CONFIG:Release>:-xHost>"
    )
    set(UBDP_PLATFORM_LIBS OpenSSL::Crypto)
endif()

set(UBDP_RUNTIME_LIBS
        Threads::Threads
        CURL::libcurl
        ZLIB::ZLIBSTATIC
        simdjson
        ${UBDP_PLATFORM_LIBS}
)

# -----------------------------------------------------------------------------
# Application
# -----------------------------------------------------------------------------
add_executable(UnhumanBinanceDataProcessor
        bin/Main.cpp

        core/URLFactory.cpp
        core/URLFactory.hpp
        core/Logo.hpp
        core/Network.cpp
        core/WebSocket.cpp
        core/ZipWriter.cpp
        core/DataWriter.cpp
        core/SRB.cpp
        core/TradeQueue.cpp
        core/DepthQueue.cpp
        core/QueueFeeder.cpp
        core/QueueFeeder.hpp
        core/DataCollector.cpp
        core/DataCollector.hpp
        core/Client.cpp
        core/StreamSrv.cpp
        core/SnapshotSrv.cpp
        core/EmergencySender.cpp

        cloud_storage_clients/S3Client.cpp

        data_sink/DataSinkFacade.cpp
        data_sink/DataSinkFacade.hpp

        enums/AssetParams.hpp
        enums/Market.hpp
        enums/StreamType.hpp
        enums/SaveTargetEnum.hpp
        enums/CmdRegEnum.hpp
        enums/BlobConnParams.cpp
        enums/BlobConnParams.hpp
        enums/TimeCfg.hpp
        enums/InstrumentMatrix.hpp
        enums/DataSinkCfg.cpp
        enums/DataSinkCfg.hpp

        utils/FileUtils.cpp
        utils/FileUtils.hpp
        utils/Runtime.cpp
)

target_link_libraries(UnhumanBinanceDataProcessor PRIVATE
        ubdp_options
        ${UBDP_RUNTIME_LIBS}
)

if(NOT CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
    message(FATAL_ERROR "Compiler command reporting requires a Ninja or Makefiles generator.")
endif()
set_target_properties(UnhumanBinanceDataProcessor PROPERTIES EXPORT_COMPILE_COMMANDS ON)

set(compilerInfoDir "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>")
set(compilerObjectDir "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/UnhumanBinanceDataProcessor.dir")
if(is_multi_config)
    string(APPEND compilerObjectDir "/$<CONFIG>")
endif()
add_custom_command(
        OUTPUT "${compilerInfoDir}/CompilerInfo.hpp"
        COMMAND "${CMAKE_COMMAND}"
                "-DcompileCommandsPath=${CMAKE_BINARY_DIR}/compile_commands.json"
                "-DsourcePath=${CMAKE_CURRENT_SOURCE_DIR}/bin/Main.cpp"
                "-DobjectPath=${compilerObjectDir}/bin/Main.cpp${CMAKE_CXX_OUTPUT_EXTENSION}"
                "-DheaderPath=${compilerInfoDir}/CompilerInfo.hpp"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/WriteCompilerInfo.cmake"
        DEPENDS "${CMAKE_BINARY_DIR}/compile_commands.json"
                "${CMAKE_CURRENT_SOURCE_DIR}/cmake/WriteCompilerInfo.cmake"
        VERBATIM
)
target_sources(UnhumanBinanceDataProcessor PRIVATE "${compilerInfoDir}/CompilerInfo.hpp")
target_include_directories(UnhumanBinanceDataProcessor PRIVATE "${compilerInfoDir}")

# -----------------------------------------------------------------------------
# Tests
# -----------------------------------------------------------------------------
if(BUILD_TESTING)
    enable_testing()
    include(cmake/Tests.cmake)
endif()
