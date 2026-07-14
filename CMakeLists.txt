cmake_minimum_required(VERSION 3.20)
project(femto CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Default to Release build (fast) unless the user overrides.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

message(STATUS "Femto: building in ${CMAKE_BUILD_TYPE} mode")

# ---- fetch dependencies ------------------------------------------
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

# ---- our headers -------------------------------------------------
include_directories(include)

# ---- test target (auto-discovers tests/*.cpp) --------------------
file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS tests/*.cpp)
add_executable(femto_tests ${TEST_SOURCES})
target_compile_options(femto_tests PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(femto_tests PRIVATE GTest::gtest_main)

enable_testing()
include(GoogleTest)
gtest_discover_tests(femto_tests)

# ---- benchmark target (auto-discovers benchmarks/*.cpp) ----------
file(GLOB_RECURSE BENCH_SOURCES CONFIGURE_DEPENDS benchmarks/*.cpp)
add_executable(femto_bench ${BENCH_SOURCES})
target_compile_options(femto_bench PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(femto_bench PRIVATE benchmark::benchmark benchmark::benchmark_main)

# ---- replay driver (differential-test harness, header-only deps) -
file(GLOB_RECURSE TOOL_SOURCES CONFIGURE_DEPENDS tools/*.cpp)
add_executable(femto_replay ${TOOL_SOURCES})
target_compile_options(femto_replay PRIVATE -Wall -Wextra -Wpedantic)
