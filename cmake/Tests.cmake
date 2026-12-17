add_library(ubdp_test_options INTERFACE)
target_link_libraries(ubdp_test_options INTERFACE ubdp_options)

if(WIN32)
    target_compile_options(ubdp_test_options INTERFACE /WX /UNDEBUG)
else()
    target_compile_options(ubdp_test_options INTERFACE -Werror -UNDEBUG)
endif()

add_executable(URLFactoryTest test/test/URLFactoryTest.cpp core/URLFactory.cpp)
target_link_libraries(URLFactoryTest PRIVATE ubdp_test_options)
add_test(NAME URLFactoryTest COMMAND URLFactoryTest)

foreach(kind IN ITEMS Concurrent Simple)
    set(target "Srb${kind}Benchmark")
    add_executable(${target} test/benchmark/${target}.cpp core/SRB.cpp utils/Runtime.cpp)
    target_link_libraries(${target} PRIVATE ubdp_options Threads::Threads simdjson)
    target_compile_definitions(${target} PRIVATE benchmarkDir="${PROJECT_SOURCE_DIR}/test/benchmark")
    add_test(NAME srb${kind}Benchmark COMMAND ${target})
    set_tests_properties(srb${kind}Benchmark PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)
endforeach()
addCompilerInfo(SrbConcurrentBenchmark test/benchmark/SrbConcurrentBenchmark.cpp)

add_executable(WsParserBenchmark test/benchmark/WsParserBenchmark.cpp core/Ws.cpp core/Network.cpp utils/Runtime.cpp)
target_link_libraries(WsParserBenchmark PRIVATE ubdp_options ${runtimeLibs})
target_compile_definitions(WsParserBenchmark PRIVATE benchmarkDir="${PROJECT_SOURCE_DIR}/test/benchmark")
add_test(NAME wsParserBenchmark COMMAND WsParserBenchmark)
set_tests_properties(wsParserBenchmark PROPERTIES RUN_SERIAL TRUE)

add_executable(PointerVectorBenchmark test/benchmark/PointerVectorBenchmark.cpp core/PointerVector.cpp utils/Runtime.cpp)
target_link_libraries(PointerVectorBenchmark PRIVATE ubdp_options Threads::Threads simdjson)
target_compile_definitions(PointerVectorBenchmark PRIVATE benchmarkDir="${PROJECT_SOURCE_DIR}/test/benchmark")
addCompilerInfo(PointerVectorBenchmark test/benchmark/PointerVectorBenchmark.cpp)
add_test(NAME pointerVectorBenchmark COMMAND PointerVectorBenchmark)
set_tests_properties(pointerVectorBenchmark PROPERTIES RUN_SERIAL TRUE)

add_executable(SrbManualTest test/test/srbManualTest.cpp core/SRB.cpp)
target_link_libraries(SrbManualTest PRIVATE ubdp_test_options)
add_test(NAME srbManualTest COMMAND SrbManualTest)

if(EXISTS "${PROJECT_SOURCE_DIR}/test/benchmark/ClientBenchmark.cpp")
    add_executable(ClientBenchmark
        test/benchmark/ClientBenchmark.cpp
        core/Client.cpp
        core/SRB.cpp
        core/Ws.cpp
        core/Network.cpp
        core/URLFactory.cpp
        utils/Runtime.cpp
    )
    target_link_libraries(ClientBenchmark PRIVATE ubdp_options ${runtimeLibs})
    addCompilerInfo(ClientBenchmark test/benchmark/ClientBenchmark.cpp)
    add_test(NAME ClientBenchmark COMMAND ClientBenchmark)
    set_tests_properties(ClientBenchmark PROPERTIES TIMEOUT 600 RUN_SERIAL TRUE)
endif()

add_executable(SrbTest
    test/test/SrbTest.cpp
    core/Client.cpp
    core/SRB.cpp
    core/Ws.cpp
    core/Network.cpp
    core/URLFactory.cpp
    utils/Runtime.cpp
)
target_link_libraries(SrbTest PRIVATE ubdp_test_options ${runtimeLibs})
add_test(NAME SrbTest COMMAND SrbTest)
set_tests_properties(SrbTest PROPERTIES TIMEOUT 60)

add_executable(QFeederTest
    test/test/QFeederTest.cpp
    core/QFeeder.cpp
    core/SRB.cpp
    core/TradeQueue.cpp
    core/DepthQueue.cpp
    utils/Runtime.cpp
)
target_link_libraries(QFeederTest PRIVATE ubdp_test_options Threads::Threads simdjson)
add_test(NAME QFeederTest COMMAND QFeederTest)
set_tests_properties(QFeederTest PROPERTIES TIMEOUT 60)

foreach(queueType IN ITEMS TradeQueue DepthQueue)
    set(testTarget "${queueType}Test")
    add_executable(${testTarget} "test/test/${testTarget}.cpp" "core/${queueType}.cpp" utils/Runtime.cpp)
    target_link_libraries(${testTarget} PRIVATE ubdp_test_options Threads::Threads simdjson)
    add_test(NAME ${testTarget} COMMAND ${testTarget})
    set_tests_properties(${testTarget} PROPERTIES LABELS "${queueType}" TIMEOUT 60)
endforeach()

find_package(Python3 3.9 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME FlightRecorderTest COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/test/test/FlightRecorderTest.py")
    set_tests_properties(FlightRecorderTest PROPERTIES TIMEOUT 20)
endif()

find_package(OpenSSL 1.1.1 QUIET COMPONENTS SSL)
find_program(wsOpenSslCli openssl)
if(TARGET OpenSSL::SSL AND wsOpenSslCli)
    set(wsCert "${CMAKE_CURRENT_BINARY_DIR}/wsBenchmarkCert.pem")
    set(wsKey "${CMAKE_CURRENT_BINARY_DIR}/wsBenchmarkKey.pem")
    add_custom_command(
        OUTPUT "${wsCert}" "${wsKey}"
        COMMAND "${wsOpenSslCli}" req -x509 -newkey rsa:2048 -nodes -days 3650
            -subj /CN=127.0.0.1 -addext "subjectAltName=IP:127.0.0.1"
            -keyout "${wsKey}" -out "${wsCert}"
        VERBATIM
    )
    add_custom_target(WsBenchmarkCertificate DEPENDS "${wsCert}" "${wsKey}")
    add_executable(WsTimestampTest test/test/WsTimestampTest.cpp core/Ws.cpp core/Network.cpp utils/Runtime.cpp)
    add_dependencies(WsTimestampTest WsBenchmarkCertificate)
    target_link_libraries(WsTimestampTest PRIVATE ubdp_test_options ${runtimeLibs} OpenSSL::SSL)
    if(WIN32)
        target_link_libraries(WsTimestampTest PRIVATE crypt32)
    endif()
    target_compile_definitions(WsTimestampTest PRIVATE wsCert="${wsCert}" wsKey="${wsKey}")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(WsTimestampTest PRIVATE UBDP_RECORDER_PATH="${CMAKE_CURRENT_BINARY_DIR}/FlightRecorder.py")
        if(Python3_Interpreter_FOUND AND EXISTS "/usr/bin/python3")
            add_test(NAME FlightRecorderIntegration COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/test/test/FlightRecorderTest.py" "$<TARGET_FILE:WsTimestampTest>")
            set_tests_properties(FlightRecorderIntegration PROPERTIES TIMEOUT 30 ENVIRONMENT "no_proxy=127.0.0.1")
        endif()
    endif()
    add_test(NAME WsTimestampTest COMMAND WsTimestampTest)
    set_tests_properties(WsTimestampTest PROPERTIES TIMEOUT 30 ENVIRONMENT "no_proxy=127.0.0.1")

    foreach(target IN ITEMS WsConcurrentBenchmark WsCurlEasyRecvBenchmark EndToEndBenchmark)
        string(SUBSTRING "${target}" 0 1 initial)
        string(TOLOWER "${initial}" initial)
        string(SUBSTRING "${target}" 1 -1 suffix)
        set(testName "${initial}${suffix}")
        add_executable(${target} test/benchmark/${target}.cpp core/Network.cpp utils/Runtime.cpp)
        add_dependencies(${target} WsBenchmarkCertificate)
        target_link_libraries(${target} PRIVATE ubdp_options ${runtimeLibs} OpenSSL::SSL)
        if(WIN32)
            target_link_libraries(${target} PRIVATE crypt32)
        endif()
        target_compile_definitions(${target} PRIVATE wsCert="${wsCert}" wsKey="${wsKey}"
            benchmarkDir="${PROJECT_SOURCE_DIR}/test/benchmark")
        addCompilerInfo(${target} test/benchmark/${target}.cpp)
        add_test(NAME ${testName} COMMAND ${target})
        set_tests_properties(${testName} PROPERTIES RUN_SERIAL TRUE TIMEOUT 900)
    endforeach()
    target_sources(WsConcurrentBenchmark PRIVATE core/Ws.cpp)
    target_sources(EndToEndBenchmark PRIVATE core/Ws.cpp core/Client.cpp core/SRB.cpp core/URLFactory.cpp)
else()
    message(STATUS "Skipping loopback TLS benchmarks (requires OpenSSL SSL development files and openssl CLI)")
endif()
