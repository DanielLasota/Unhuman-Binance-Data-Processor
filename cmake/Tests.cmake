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

add_executable(SrbBenchmark test/benchmark/SrbBenchmark.cpp core/SRB.cpp)
target_link_libraries(SrbBenchmark PRIVATE ubdp_options)
addCompilerInfo(SrbBenchmark test/benchmark/SrbBenchmark.cpp)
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
target_link_libraries(ClientBenchmark PRIVATE ubdp_options ${runtimeLibs})
addCompilerInfo(ClientBenchmark test/benchmark/ClientBenchmark.cpp)
add_test(NAME ClientBenchmark COMMAND ClientBenchmark)
set_tests_properties(ClientBenchmark PROPERTIES TIMEOUT 600 RUN_SERIAL TRUE)

add_executable(SrbTest
    test/test/SrbTest.cpp
    core/Client.cpp
    core/SRB.cpp
    core/WebSocket.cpp
    core/Network.cpp
    core/URLFactory.cpp
    utils/Runtime.cpp
)
target_link_libraries(SrbTest PRIVATE ubdp_test_options ${runtimeLibs})
add_test(NAME SrbTest COMMAND SrbTest)
set_tests_properties(SrbTest PROPERTIES TIMEOUT 60)

add_executable(QueueFeederTest
    test/test/QueueFeederTest.cpp
    core/QueueFeeder.cpp
    core/SRB.cpp
    core/TradeQueue.cpp
    core/DepthQueue.cpp
    utils/Runtime.cpp
)
target_link_libraries(QueueFeederTest PRIVATE ubdp_test_options Threads::Threads simdjson)
add_test(NAME QueueFeederTest COMMAND QueueFeederTest)
set_tests_properties(QueueFeederTest PROPERTIES TIMEOUT 60)

foreach(queueType IN ITEMS TradeQueue DepthQueue)
    set(testTarget "${queueType}Test")
    add_executable(${testTarget} "test/test/${testTarget}.cpp" "core/${queueType}.cpp" utils/Runtime.cpp)
    target_link_libraries(${testTarget} PRIVATE ubdp_test_options Threads::Threads simdjson)
    add_test(NAME ${testTarget} COMMAND ${testTarget})
    set_tests_properties(${testTarget} PROPERTIES LABELS "${queueType}" TIMEOUT 60)
endforeach()
