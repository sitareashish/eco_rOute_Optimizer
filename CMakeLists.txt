cmake_minimum_required(VERSION 3.20)
project(femto CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

message(STATUS "Femto: building in ${CMAKE_BUILD_TYPE} mode")

# Optional sanitizer: cmake -S . -B build-tsan -DFEMTO_SANITIZER=thread
set(FEMTO_SANITIZER "" CACHE STRING "Sanitizer: address | thread | undefined")
if(FEMTO_SANITIZER)
    message(STATUS "Femto: enabling -fsanitize=${FEMTO_SANITIZER}")
    add_compile_options(-fsanitize=${FEMTO_SANITIZER} -g -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${FEMTO_SANITIZER})
endif()

find_package(Threads REQUIRED)

include(FetchContent)

FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
)
FetchContent_MakeAvailable(googletest)

set(BENCHMARK_ENABLE_TESTING  OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_INSTALL  OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    benchmark
    URL https://github.com/google/benchmark/archive/refs/tags/v1.9.1.tar.gz
)
FetchContent_MakeAvailable(benchmark)

include_directories(include)

# ---- tests (auto-discovers tests/*.cpp) --------------------------
file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS tests/*.cpp)
add_executable(femto_tests ${TEST_SOURCES})
target_compile_options(femto_tests PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(femto_tests PRIVATE GTest::gtest_main Threads::Threads)

enable_testing()
# Under a sanitizer, gtest_discover_tests can crash while listing tests on some
# toolchains; register the whole binary as one ctest instead.
if(FEMTO_SANITIZER)
    add_test(NAME femto_tests COMMAND femto_tests)
else()
    include(GoogleTest)
    gtest_discover_tests(femto_tests)
endif()

# ---- benchmarks (auto-discovers benchmarks/*.cpp) ----------------
file(GLOB_RECURSE BENCH_SOURCES CONFIGURE_DEPENDS benchmarks/*.cpp)
add_executable(femto_bench ${BENCH_SOURCES})
target_compile_options(femto_bench PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(femto_bench PRIVATE benchmark::benchmark benchmark::benchmark_main)

# ---- replay driver (tools/*.cpp) ---------------------------------
file(GLOB_RECURSE TOOL_SOURCES CONFIGURE_DEPENDS tools/*.cpp)
add_executable(femto_replay ${TOOL_SOURCES})
target_compile_options(femto_replay PRIVATE -Wall -Wextra -Wpedantic)

# ---- apps (one executable per file) ------------------------------
add_executable(femto_pipeline apps/pipeline_main.cpp)
target_compile_options(femto_pipeline PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(femto_pipeline PRIVATE Threads::Threads)

add_executable(femto_pipeline_rt apps/pipeline_rt_main.cpp)
target_compile_options(femto_pipeline_rt PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(femto_pipeline_rt PRIVATE Threads::Threads)

add_executable(femto_sequencer apps/sequencer_main.cpp)
target_compile_options(femto_sequencer PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(femto_sequencer PRIVATE Threads::Threads)

add_executable(femto_snapshot apps/snapshot_main.cpp)
target_compile_options(femto_snapshot PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(femto_snapshot PRIVATE Threads::Threads)

add_executable(femto_wire apps/wire_main.cpp)
target_compile_options(femto_wire PRIVATE -Wall -Wextra -Wpedantic)

add_executable(femto_feed apps/feed_main.cpp)
target_compile_options(femto_feed PRIVATE -Wall -Wextra -Wpedantic)

add_executable(femto_publisher apps/publisher_main.cpp)
target_compile_options(femto_publisher PRIVATE -Wall -Wextra -Wpedantic)

add_executable(femto_gateway apps/gateway_main.cpp)
target_compile_options(femto_gateway PRIVATE -Wall -Wextra -Wpedantic)

add_executable(femto_report apps/report_main.cpp)
target_compile_options(femto_report PRIVATE -Wall -Wextra -Wpedantic)

add_executable(femto_lifecycle apps/lifecycle_main.cpp)
target_compile_options(femto_lifecycle PRIVATE -Wall -Wextra -Wpedantic)
