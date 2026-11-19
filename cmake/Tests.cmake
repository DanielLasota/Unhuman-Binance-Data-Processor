add_library(ubdp_test_options INTERFACE)
target_link_libraries(ubdp_test_options INTERFACE ubdp_options)

if(WIN32)
    target_compile_options(ubdp_test_options INTERFACE /WX /UNDEBUG)
else()
    target_compile_options(ubdp_test_options INTERFACE -Werror -UNDEBUG)
endif()

# -----------------------------------------------------------------------------
# URLFactory
# -----------------------------------------------------------------------------
add_executable(URLFactoryTest
    test/test/URLFactoryTest.cpp
    core/URLFactory.cpp
)
target_link_libraries(URLFactoryTest PRIVATE ubdp_test_options)
add_test(NAME URLFactoryTest COMMAND URLFactoryTest)

add_executable(SrbBenchmark test/benchmark/SrbBenchmark.cpp core/SRB.cpp)
target_link_libraries(SrbBenchmark PRIVATE ubdp_test_options)
add_test(NAME srbBenchmark COMMAND SrbBenchmark)
set_tests_properties(srbBenchmark PROPERTIES RUN_SERIAL TRUE)

add_executable(SrbManualTest test/test/srbManualTest.cpp core/SRB.cpp)
target_link_libraries(SrbManualTest PRIVATE ubdp_test_options)
add_test(NAME srbManualTest COMMAND SrbManualTest)

add_executable(ClientBenchmark
    test/benchmark/ClientBenchmark.cpp
    core/Client.cpp
    core/SRB.cpp
    core/WebSocket.cpp
    core/Network.cpp
    core/URLFactory.cpp
    utils/Runtime.cpp
)
target_link_libraries(ClientBenchmark PRIVATE ubdp_test_options ${UBDP_RUNTIME_LIBS})
add_test(NAME ClientBenchmark COMMAND ClientBenchmark)
set_tests_properties(ClientBenchmark PROPERTIES TIMEOUT 600 RUN_SERIAL TRUE)

# -----------------------------------------------------------------------------
# Queue tests: keep one executable per queue and register every test_* function
# separately with CTest. Requires the test executable to accept a test name.
# -----------------------------------------------------------------------------
set(previous_queue_test "")

foreach(queue_type IN ITEMS TradeQueue DepthQueue)
    set(test_target "${queue_type}Test")
    set(test_source "${PROJECT_SOURCE_DIR}/test/test/${test_target}.cpp")

    add_executable(${test_target}
        "${test_source}"
        "core/${queue_type}.cpp"
        utils/Runtime.cpp
    )
    target_link_libraries(${test_target} PRIVATE
        ubdp_test_options
        Threads::Threads
        simdjson
    )

    # Reconfigure CMake if new test_* functions are added to this source file.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${test_source}")
    file(STRINGS "${test_source}" test_functions
        REGEX "^[ ]*static void test_[a-z0-9_]+\\("
    )

    foreach(test_function IN LISTS test_functions)
        string(REGEX MATCH "test_[a-z0-9_]+" test_name "${test_function}")
        set(ctest_name "Test${queue_type}::${test_name}")

        add_test(NAME "${ctest_name}" COMMAND ${test_target} "${test_name}")
        set_tests_properties("${ctest_name}" PROPERTIES
            LABELS "${queue_type}"
            TIMEOUT 60
        )

        # Preserve the execution-order chain from the original file.
        if(previous_queue_test)
            set_tests_properties("${ctest_name}" PROPERTIES
                DEPENDS "${previous_queue_test}"
            )
        endif()
        set(previous_queue_test "${ctest_name}")
    endforeach()
endforeach()

# -----------------------------------------------------------------------------
# Runtime
# -----------------------------------------------------------------------------
if(NOT EXISTS "${PROJECT_SOURCE_DIR}/core/ArchiveSegmentStore.cpp")
    message(STATUS "Skipping runtime/integration tests: ArchiveSegmentStore.cpp is absent")
    return()
endif()

add_executable(RuntimeTest
    test/test/RuntimeTest.cpp
    test/test/SrbTest.cpp
    test/test/CollectorTest.cpp
    core/Client.cpp
    core/QueueFeeder.cpp
    core/DataCollector.cpp
    core/TradeQueue.cpp
    core/DepthQueue.cpp
    core/StreamSrv.cpp
    data_sink/DataSinkFacade.cpp
    enums/BlobConnParams.cpp
    enums/DataSinkCfg.cpp
    core/SRB.cpp
    core/WebSocket.cpp
    core/Network.cpp
    core/ZipWriter.cpp
    core/DataWriter.cpp
    core/EmergencySender.cpp
    core/ArchiveSegmentStore.cpp
    core/SnapshotSrv.cpp
    core/URLFactory.cpp
    cloud_storage_clients/S3Client.cpp
    utils/FileUtils.cpp
    utils/Runtime.cpp
)
target_link_libraries(RuntimeTest PRIVATE
    ubdp_test_options
    ${UBDP_RUNTIME_LIBS}
)
add_test(NAME RuntimeTest COMMAND RuntimeTest)
set_tests_properties(RuntimeTest PROPERTIES TIMEOUT 90)

# -----------------------------------------------------------------------------
# Integration
# -----------------------------------------------------------------------------
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME ArchiveUploadTest
    COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/test/test/ArchiveUploadTest.py"
        "$<TARGET_FILE:RuntimeTest>"
)
set_tests_properties(ArchiveUploadTest PROPERTIES TIMEOUT 120)
find_program(UBDP_OPENSSL_EXECUTABLE
    NAMES openssl
    HINTS "C:/Program Files/Git/usr/bin"
    REQUIRED
)

add_test(NAME IntegrationTest
    COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/test/test/IntegrationTest.py"
        --application "$<TARGET_FILE:RuntimeTest>"
        --runtime "$<TARGET_FILE:RuntimeTest>"
        --openssl "${UBDP_OPENSSL_EXECUTABLE}"
)
set_tests_properties(IntegrationTest PROPERTIES TIMEOUT 180)
