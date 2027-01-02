cmake_minimum_required(VERSION 3.30)

get_property(isMultiConfig GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(isMultiConfig)
    set(CMAKE_CONFIGURATION_TYPES "Release;Debug" CACHE STRING "Build configurations" FORCE)
elseif(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build configuration" FORCE)
endif()

project(UnhumanBinanceDataProcessor LANGUAGES C CXX)

if(NOT CMAKE_C_COMPILER_ID STREQUAL "IntelLLVM" OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "IntelLLVM")
    message(FATAL_ERROR "Use the Intel oneAPI compiler.")
endif()

if(NOT CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
    message(FATAL_ERROR "Compiler command reporting requires a Ninja or Makefiles generator.")
endif()

option(BUILD_TESTING "Build offline regression tests" OFF)

find_package(Threads REQUIRED)
include(cmake/Dependencies.cmake)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(ubdp_options INTERFACE)
target_include_directories(ubdp_options INTERFACE "${PROJECT_SOURCE_DIR}")
target_compile_definitions(ubdp_options INTERFACE _CRT_SECURE_NO_WARNINGS NOMINMAX)

set(runtimeLibs Threads::Threads CURL::libcurl ZLIB::ZLIBSTATIC simdjson)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")
    message(FATAL_ERROR "The ENA data plane requires Linux x86_64.")
endif()

set(FLAGS_INTEL -Wall -Wextra -fp-model=precise -qopt-streaming-stores=never)
set(intelDebugFlags -O0 -g)
set(intelReleaseFlags -O3 -xHost)
list(APPEND runtimeLibs OpenSSL::SSL OpenSSL::Crypto)

target_compile_options(ubdp_options INTERFACE
    ${FLAGS_INTEL}
    "$<$<CONFIG:Debug>:${intelDebugFlags}>"
    "$<$<CONFIG:Release>:${intelReleaseFlags}>"
)

add_library(ingress STATIC core/Client.cpp core/Dpdk.cpp core/Tcp.cpp core/Ws.cpp)
target_link_libraries(ingress PUBLIC ubdp_options lwip ${runtimeLibs} PRIVATE PkgConfig::dpdk PkgConfig::psx)

add_executable(UnhumanBinanceDataProcessor
    bin/Main.cpp
    cloud_storage_clients/S3Client.cpp
    core/DataCollector.cpp
    core/DataWriter.cpp
    core/DepthQueue.cpp
    core/EmergencySender.cpp
    core/Network.cpp
    core/QFeeder.cpp
    core/SnapshotSrv.cpp
    core/SRB.cpp
    core/StreamSrv.cpp
    core/TradeQueue.cpp
    core/URLFactory.cpp
    core/ZipWriter.cpp
    data_sink/DataSinkFacade.cpp
    enums/BlobConnParams.cpp
    enums/DataSinkCfg.cpp
    utils/FileUtils.cpp
    utils/Runtime.cpp
)
target_link_libraries(UnhumanBinanceDataProcessor PRIVATE ingress)
function(addCompilerInfo target source)
    set_target_properties(${target} PROPERTIES EXPORT_COMPILE_COMMANDS ON)
    set(compilerInfoDir "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/${target}")
    set(compilerInfoHeader "${compilerInfoDir}/CompilerInfo.hpp")
    set(compilerObjectDir "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/${target}.dir")
    if(isMultiConfig)
        string(APPEND compilerObjectDir "/$<CONFIG>")
    endif()

    add_custom_command(
        OUTPUT "${compilerInfoHeader}"
        COMMAND "${CMAKE_COMMAND}"
            "-DcompileCommandsPath=${CMAKE_BINARY_DIR}/compile_commands.json"
            "-DsourcePath=${CMAKE_CURRENT_SOURCE_DIR}/${source}"
            "-DobjectPath=${compilerObjectDir}/${source}${CMAKE_CXX_OUTPUT_EXTENSION}"
            "-DheaderPath=${compilerInfoHeader}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/WriteCompilerInfo.cmake"
        DEPENDS
            "${CMAKE_BINARY_DIR}/compile_commands.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/WriteCompilerInfo.cmake"
        VERBATIM
    )
    target_sources(${target} PRIVATE "${compilerInfoHeader}")
    target_include_directories(${target} PRIVATE "${compilerInfoDir}")
endfunction()

addCompilerInfo(UnhumanBinanceDataProcessor bin/Main.cpp)

if(BUILD_TESTING)
    enable_testing()
    include(cmake/Tests.cmake)
endif()
