add_library(ubdp_test_options INTERFACE)
target_link_libraries(ubdp_test_options INTERFACE ubdp_options)

target_compile_options(ubdp_test_options INTERFACE -Werror -UNDEBUG)

add_test(NAME DeploymentTest COMMAND bash test/test/DeploymentTest.sh)
set_tests_properties(DeploymentTest PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

add_executable(URLFactoryTest test/test/URLFactoryTest.cpp core/URLFactory.cpp)
target_link_libraries(URLFactoryTest PRIVATE ubdp_test_options)
add_test(NAME URLFactoryTest COMMAND URLFactoryTest)

add_executable(ConfigurationTest test/test/ConfigurationTest.cpp enums/DataSinkCfg.cpp enums/BlobConnParams.cpp utils/Runtime.cpp)
target_link_libraries(ConfigurationTest PRIVATE ubdp_test_options simdjson Threads::Threads)
add_test(NAME ConfigurationTest COMMAND ConfigurationTest)

add_executable(ContinuityTest test/test/ContinuityTest.cpp)
target_link_libraries(ContinuityTest PRIVATE ubdp_test_options Threads::Threads)
add_test(NAME ContinuityTest COMMAND ContinuityTest)

foreach(kind IN ITEMS Concurrent Simple)
    set(target "Srb${kind}Benchmark")
    add_executable(${target} test/benchmark/${target}.cpp core/SRB.cpp utils/Runtime.cpp)
    target_link_libraries(${target} PRIVATE ubdp_options Threads::Threads simdjson)
    target_compile_definitions(${target} PRIVATE benchmarkDir="${PROJECT_SOURCE_DIR}/test/benchmark")
    add_test(NAME srb${kind}Benchmark COMMAND ${target})
    set_tests_properties(srb${kind}Benchmark PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)
endforeach()
addCompilerInfo(SrbConcurrentBenchmark test/benchmark/SrbConcurrentBenchmark.cpp)

add_executable(WsParserBenchmark test/benchmark/WsParserBenchmark.cpp core/Network.cpp utils/Runtime.cpp)
target_link_libraries(WsParserBenchmark PRIVATE ingress)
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

add_executable(SrbTest
    test/test/SrbTest.cpp
    core/SRB.cpp
    core/Network.cpp
    core/URLFactory.cpp
    utils/Runtime.cpp
)
target_link_libraries(SrbTest PRIVATE ubdp_test_options ingress)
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

find_package(OpenSSL 3.0 REQUIRED COMPONENTS SSL)
find_program(wsOpenSslCli openssl)
if(TARGET OpenSSL::SSL AND wsOpenSslCli)
    set(wsCert "${CMAKE_CURRENT_BINARY_DIR}/wsFixtureCert.pem")
    set(wsKey "${CMAKE_CURRENT_BINARY_DIR}/wsFixtureKey.pem")
    add_custom_command(
        OUTPUT "${wsCert}" "${wsKey}"
        COMMAND "${wsOpenSslCli}" req -x509 -newkey rsa:2048 -nodes -days 3650
            -subj /CN=stream.binance.com -addext "subjectAltName=DNS:stream.binance.com,DNS:fstream.binance.com,DNS:api.binance.com,DNS:fapi.binance.com,DNS:s3.us-west-001.backblazeb2.com"
            -keyout "${wsKey}" -out "${wsCert}"
        VERBATIM
    )
    add_custom_target(WsBenchmarkCertificate DEPENDS "${wsCert}" "${wsKey}")
    find_library(ringPmd NAMES rte_net_ring HINTS ${dpdk_LIBRARY_DIRS} REQUIRED)
    function(addIngressTest target source)
        add_executable(${target} ${source} core/Network.cpp utils/Runtime.cpp core/SRB.cpp core/URLFactory.cpp)
        add_dependencies(${target} WsBenchmarkCertificate)
        target_link_libraries(${target} PRIVATE ingress PkgConfig::dpdk "${ringPmd}")
        target_compile_definitions(${target} PRIVATE wsCert="${wsCert}" wsKey="${wsKey}" benchmarkDir="${PROJECT_SOURCE_DIR}/test/benchmark")
    endfunction()
    set(collectorSources cloud_storage_clients/S3Client.cpp core/DataWriter.cpp core/ZipWriter.cpp
        core/DataCollector.cpp core/TradeQueue.cpp core/DepthQueue.cpp enums/BlobConnParams.cpp utils/FileUtils.cpp)
    addIngressTest(RotationTest test/test/RotationTest.cpp)
    target_sources(RotationTest PRIVATE core/StreamSrv.cpp core/QFeeder.cpp core/SnapshotSrv.cpp ${collectorSources})
    target_link_options(RotationTest PRIVATE -Wl,--wrap=curl_easy_perform)
    target_link_libraries(RotationTest PRIVATE ubdp_test_options)
    add_test(NAME RotationTest COMMAND RotationTest)
    add_test(NAME SessionAgeTest COMMAND RotationTest reuse 6)
    add_test(NAME ShutdownPressureTest COMMAND RotationTest shutdown)
    add_test(NAME FourStreamBurstTest COMMAND RotationTest burst)
    add_test(NAME FourStreamPacedTest COMMAND RotationTest burst 257 2 48 4 24)
    set_tests_properties(RotationTest SessionAgeTest FourStreamBurstTest FourStreamPacedTest ShutdownPressureTest
        PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME ArchiveAuditTest COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/test/test/ArchiveAuditTest.py")
    add_test(NAME ZipPipelineTest COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/test/test/ZipPipelineTest.py"
        "$<TARGET_FILE:RotationTest>")
    add_test(NAME CloudPipelineTest COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/test/test/PersistenceTest.py"
        "$<TARGET_FILE:RotationTest>" "${wsCert}" "${wsKey}" cloud)
    set_tests_properties(ZipPipelineTest CloudPipelineTest PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
    addIngressTest(PersistenceTest test/test/PersistenceTest.cpp)
    target_sources(PersistenceTest PRIVATE ${collectorSources} core/SnapshotSrv.cpp core/EmergencySender.cpp)
    target_link_libraries(PersistenceTest PRIVATE ubdp_test_options)
    target_link_options(PersistenceTest PRIVATE -Wl,--wrap=curl_easy_perform)
    add_test(NAME PersistenceTest COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/test/test/PersistenceTest.py"
        "$<TARGET_FILE:PersistenceTest>" "${wsCert}" "${wsKey}")
    set_tests_properties(PersistenceTest PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
    addIngressTest(WsTimestampTest test/test/WsTimestampTest.cpp)
    target_link_libraries(WsTimestampTest PRIVATE ubdp_test_options)
    addIngressTest(EndToEndBenchmark test/benchmark/EndToEndBenchmark.cpp)
    add_test(NAME endToEndBenchmark COMMAND EndToEndBenchmark)
    set_tests_properties(endToEndBenchmark PROPERTIES TIMEOUT 900 RUN_SERIAL TRUE)
    add_test(NAME WsTimestampTest COMMAND WsTimestampTest)
    add_test(NAME TlsUntrustedTest COMMAND WsTimestampTest untrusted)
    add_test(NAME TlsHostnameTest COMMAND WsTimestampTest hostname)
    add_test(NAME CloseTimeoutTest COMMAND WsTimestampTest silent)
    add_test(NAME SocketIsolationTest COMMAND WsTimestampTest isolation)
    add_test(NAME TlsTruncationTest COMMAND WsTimestampTest truncate)
    add_test(NAME TlsCloseNotifyTest COMMAND WsTimestampTest missing-notify)
    add_test(NAME TlsAlertResetTest COMMAND WsTimestampTest alert-reset)
    add_test(NAME Tls12Test COMMAND WsTimestampTest tls12)
    add_test(NAME PingPressureTest COMMAND WsTimestampTest ping)
    add_test(NAME PartialDrainTest COMMAND WsTimestampTest partial)
    add_test(NAME BurstControlTest COMMAND WsTimestampTest control)
    add_test(NAME PacketExhaustionTest COMMAND WsTimestampTest packets)
    add_test(NAME DeviceResetTest COMMAND WsTimestampTest reset)
    add_test(NAME PeerResetTest COMMAND WsTimestampTest rst)
    add_test(NAME TxPressureTest COMMAND WsTimestampTest tx)
    add_test(NAME RxPressureTest COMMAND WsTimestampTest rx)
    add_test(NAME RxOverrunTest COMMAND WsTimestampTest overrun)
    add_test(NAME RxTimeoutTest COMMAND WsTimestampTest stuck)
    set_tests_properties(TlsUntrustedTest TlsHostnameTest CloseTimeoutTest TlsTruncationTest TlsCloseNotifyTest
        SocketIsolationTest Tls12Test PingPressureTest PartialDrainTest BurstControlTest PacketExhaustionTest DeviceResetTest PeerResetTest
        TlsAlertResetTest TxPressureTest RxPressureTest RxOverrunTest RxTimeoutTest PROPERTIES TIMEOUT 15 RUN_SERIAL TRUE)
    add_test(NAME WindowLargeMessageTest COMMAND WsTimestampTest large)
    add_test(NAME WindowRecoveryTest COMMAND WsTimestampTest recover)
    add_test(NAME WindowSmallSegmentsTest COMMAND WsTimestampTest small)
    add_test(NAME WindowExhaustionTest COMMAND WsTimestampTest exhaust)
    set_tests_properties(WsTimestampTest WindowLargeMessageTest WindowRecoveryTest WindowSmallSegmentsTest
        WindowExhaustionTest PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
else()
    message(FATAL_ERROR "Testing requires the openssl executable")
endif()
