cmake_minimum_required(VERSION 3.25)
project(UnhumanBinanceDataProcessor LANGUAGES C CXX)

if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "IntelLLVM" OR NOT CMAKE_C_COMPILER_ID STREQUAL "IntelLLVM")
    message(FATAL_ERROR "Use the Intel oneAPI compiler.")
endif()

if(CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_CONFIGURATION_TYPES "Debug;Release" CACHE STRING "Build configurations" FORCE)
elseif(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build configuration" FORCE)
endif()

if(WIN32)
    set(FLAGS_INTEL /O3 /QxHost)
else()
    set(FLAGS_INTEL -O3 -xHost)
endif()

find_package(Threads REQUIRED)
option(BUILD_TESTING "Build offline regression tests" OFF)
include(cmake/Dependencies.cmake)

add_executable(UnhumanBinanceDataProcessor
    bin/Main.cpp
    core/URLFactory.cpp
    core/URLFactory.hpp
    core/Logo.hpp
    data_sink/DataSinkFacade.hpp
    data_listener/DataListenerFacade.hpp
    enums/AssetParams.hpp
    enums/Market.hpp
    enums/StreamType.hpp
    enums/SaveTargetEnum.hpp
    enums/CmdRegEnum.hpp
    enums/BlobConnParams.hpp
    enums/TimeCfg.hpp
    enums/InstrumentMatrix.hpp
    enums/DataSinkCfg.hpp
    utils/FileUtils.cpp
    utils/FileUtils.hpp
    enums/DataSinkCfg.cpp
    utils/Runtime.cpp
    core/Network.cpp
    core/WebSocket.cpp
    core/ZipWriter.cpp
    core/DataWriter.cpp
    core/SharedRingBuffer.cpp
    core/TradeQueue.cpp
    core/DifferenceDepthQueue.cpp
    core/ArchiveSegmentStore.cpp
    core/DataCollector.cpp
    core/Client.cpp
    core/StreamSrv.cpp
    core/SnapshotSrv.cpp
    core/EmergencySender.cpp
    cloud_storage_clients/S3Client.cpp
    data_sink/DataSinkFacade.cpp
    data_listener/DataListenerFacade.cpp
)

target_link_libraries(UnhumanBinanceDataProcessor PRIVATE Threads::Threads)
target_link_libraries(UnhumanBinanceDataProcessor PRIVATE CURL::libcurl ZLIB::ZLIBSTATIC simdjson)
if(WIN32)
    target_link_libraries(UnhumanBinanceDataProcessor PRIVATE bcrypt ws2_32)
else()
    target_link_libraries(UnhumanBinanceDataProcessor PRIVATE OpenSSL::Crypto)
endif()

set(projectTargets UnhumanBinanceDataProcessor)
if(BUILD_TESTING)
    enable_testing()
    add_executable(URLFactoryTest test/URLFactoryTest.cpp core/URLFactory.cpp)
    add_test(NAME URLFactoryTest COMMAND URLFactoryTest)
    set(previousQueueTest "")
    foreach(queueType IN ITEMS TradeQueue DifferenceDepthQueue)
        add_executable(${queueType}Test test/${queueType}Test.cpp core/${queueType}.cpp utils/Runtime.cpp)
        target_link_libraries(${queueType}Test PRIVATE Threads::Threads simdjson)
        if(WIN32)
            target_compile_options(${queueType}Test PRIVATE /WX /UNDEBUG)
        else()
            target_compile_options(${queueType}Test PRIVATE -Werror -UNDEBUG)
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/test/${queueType}Test.cpp")
        file(STRINGS "test/${queueType}Test.cpp" queueTestFunctions REGEX "^[ ]*static void test_[a-z0-9_]+\\(")
        foreach(queueTestFunction IN LISTS queueTestFunctions)
            string(REGEX MATCH "test_[a-z0-9_]+" queueTestName "${queueTestFunction}")
            set(queueTestId "Test${queueType}::${queueTestName}")
            add_test(NAME "${queueTestId}" COMMAND ${queueType}Test "${queueTestName}")
            set_tests_properties("${queueTestId}" PROPERTIES LABELS "${queueType}" TIMEOUT 60)
            if(previousQueueTest)
                set_tests_properties("${queueTestId}" PROPERTIES DEPENDS "${previousQueueTest}")
            endif()
            set(previousQueueTest "${queueTestId}")
        endforeach()
        list(APPEND projectTargets ${queueType}Test)
    endforeach()
    add_executable(RuntimeTest test/RuntimeTest.cpp core/SharedRingBuffer.cpp core/WebSocket.cpp core/Network.cpp core/ZipWriter.cpp core/DataWriter.cpp core/EmergencySender.cpp cloud_storage_clients/S3Client.cpp utils/Runtime.cpp)
    target_link_libraries(RuntimeTest PRIVATE Threads::Threads CURL::libcurl ZLIB::ZLIBSTATIC simdjson)
    if(WIN32)
        target_link_libraries(RuntimeTest PRIVATE bcrypt ws2_32)
        target_compile_options(URLFactoryTest PRIVATE /WX /UNDEBUG)
        target_compile_options(RuntimeTest PRIVATE /WX /UNDEBUG)
    else()
        target_link_libraries(RuntimeTest PRIVATE OpenSSL::Crypto)
        target_compile_options(URLFactoryTest PRIVATE -Werror -UNDEBUG)
        target_compile_options(RuntimeTest PRIVATE -Werror -UNDEBUG)
    endif()
    add_test(NAME RuntimeTest COMMAND RuntimeTest)
    set_tests_properties(RuntimeTest PROPERTIES TIMEOUT 90)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    find_program(opensslExecutable openssl HINTS "C:/Program Files/Git/usr/bin" REQUIRED)
    add_test(NAME IntegrationTest COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/test/IntegrationTest.py" --application "$<TARGET_FILE:UnhumanBinanceDataProcessor>" --runtime "$<TARGET_FILE:RuntimeTest>" --openssl "${opensslExecutable}")
    set_tests_properties(IntegrationTest PROPERTIES TIMEOUT 180)
    list(APPEND projectTargets URLFactoryTest RuntimeTest)
endif()

foreach(projectTarget IN LISTS projectTargets)
    target_compile_features(${projectTarget} PRIVATE cxx_std_26)
    set_target_properties(${projectTarget} PROPERTIES CXX_EXTENSIONS OFF)
    target_include_directories(${projectTarget} PRIVATE "${PROJECT_SOURCE_DIR}")
    if(WIN32)
        target_compile_options(${projectTarget} PRIVATE /W4 /EHsc /fp:precise /Qopt-streaming-stores:never "$<$<CONFIG:Debug>:/Od;/Zi>" "$<$<CONFIG:Release>:${FLAGS_INTEL}>")
        target_link_options(${projectTarget} PRIVATE "$<$<CONFIG:Debug>:/DEBUG>")
    else()
        target_compile_options(${projectTarget} PRIVATE -Wall -Wextra -fp-model=precise -qopt-streaming-stores=never "$<$<CONFIG:Debug>:-O0;-g>" "$<$<CONFIG:Release>:${FLAGS_INTEL}>")
    endif()
    target_compile_definitions(${projectTarget} PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
endforeach()
