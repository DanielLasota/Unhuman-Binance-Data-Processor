cmake_minimum_required(VERSION 3.25)
project(UnhumanBinanceDataProcessor LANGUAGES CXX)

if(NOT WIN32 OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "IntelLLVM")
    message(FATAL_ERROR "Use Intel oneAPI icx-cl on Windows for this initial configuration.")
endif()

if(CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_CONFIGURATION_TYPES "Debug;Release" CACHE STRING "Build configurations" FORCE)
elseif(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build configuration" FORCE)
endif()

set(FLAGS_INTEL
    /O3
    /QxHost
)

find_package(Threads REQUIRED)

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
)

target_link_libraries(UnhumanBinanceDataProcessor PRIVATE Threads::Threads)

set(projectTargets UnhumanBinanceDataProcessor)
option(BUILD_TESTING "Build offline regression tests" OFF)
if(BUILD_TESTING)
    enable_testing()
    add_executable(URLFactoryTest test/URLFactoryTest.cpp core/URLFactory.cpp)
    target_compile_options(URLFactoryTest PRIVATE /WX /UNDEBUG)
    add_test(NAME URLFactoryTest COMMAND URLFactoryTest)
    list(APPEND projectTargets URLFactoryTest)
endif()

foreach(projectTarget IN LISTS projectTargets)
    target_compile_features(${projectTarget} PRIVATE cxx_std_26)
    set_target_properties(${projectTarget} PROPERTIES CXX_EXTENSIONS OFF)
    target_include_directories(${projectTarget} PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_options(${projectTarget} PRIVATE
        /W4
        /EHsc
        /fp:precise
        /Qopt-streaming-stores:never
        "$<$<CONFIG:Debug>:/Od;/Zi>"
        "$<$<CONFIG:Release>:${FLAGS_INTEL}>"
    )
    target_link_options(${projectTarget} PRIVATE "$<$<CONFIG:Debug>:/DEBUG>")
endforeach()
