cmake_minimum_required(VERSION 3.20)
project(ZephyrKV
    VERSION 0.1.0
    LANGUAGES CXX
    DESCRIPTION "A lightweight LSM-Tree based key-value storage engine"
)

# ------------------------------------------------------------------------
# C++20 is required.  We rely on concepts, <=> three-way comparison, and
# <ranges> / std::span throughout the codebase.
# ------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ZEPHYRKV_ENABLE_ASAN "Enable AddressSanitizer for Debug builds" ON)

# Compiler warnings.  `-Wnon-virtual-dtor` guards against leaking memory
# through polymorphic base pointers, `-Woverloaded-virtual` catches
# accidental hiding in derived classes.
add_compile_options(
    -Wall -Wextra -Wpedantic
    -Wno-unused-parameter
    -Woverloaded-virtual
    -Wnon-virtual-dtor
)

# Debug / Release flags
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Build type" FORCE)
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND ZEPHYRKV_ENABLE_ASAN)
    add_compile_options(-g -O0 -fsanitize=address -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address)
elseif(CMAKE_BUILD_TYPE STREQUAL "Release")
    add_compile_options(-O2 -DNDEBUG)
endif()

# Include paths
include_directories(${PROJECT_SOURCE_DIR}/include)
include_directories(${PROJECT_SOURCE_DIR}/src)

# Collect source files
file(GLOB_RECURSE LIB_SOURCES
    "src/util/*.cpp"
    "src/memtable/*.cpp"
    "src/wal/*.cpp"
    "src/sstable/*.cpp"
    "src/filter/*.cpp"
    "src/compaction/*.cpp"
    "src/db/*.cpp"
)

# Core library
add_library(zephyrkv STATIC ${LIB_SOURCES})
target_include_directories(zephyrkv PUBLIC
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/src
)
find_package(Threads REQUIRED)
target_link_libraries(zephyrkv PUBLIC Threads::Threads)

# GoogleTest via FetchContent
include(FetchContent)
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.14.0
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

include(CTest)

# Test executable helper
function(add_zephyr_test TEST_NAME TEST_SOURCE)
    add_executable(${TEST_NAME} ${TEST_SOURCE})
    target_link_libraries(${TEST_NAME} PRIVATE zephyrkv GTest::gtest_main)
    add_test(NAME ${TEST_NAME} COMMAND ${TEST_NAME})
endfunction()

# Benchmarks (standalone executables, no GTest)
function(add_zephyr_bench BENCH_NAME BENCH_SOURCE)
    add_executable(${BENCH_NAME} ${BENCH_SOURCE})
    target_link_libraries(${BENCH_NAME} PRIVATE zephyrkv)
endfunction()

add_zephyr_bench(bench_write bench/bench_write.cpp)
add_zephyr_bench(perf_acceptance bench/perf_acceptance.cpp)
add_executable(crash_helper tests/crash_helper.cpp)
target_link_libraries(crash_helper PRIVATE zephyrkv)

# Tests
add_zephyr_test(slice_test tests/slice_test.cpp)
add_zephyr_test(status_test tests/status_test.cpp)
add_zephyr_test(coding_test tests/coding_test.cpp)
add_zephyr_test(crc32_test tests/crc32_test.cpp)
add_zephyr_test(skiplist_test tests/skiplist_test.cpp)
add_zephyr_test(memtable_test tests/memtable_test.cpp)
add_zephyr_test(wal_test tests/wal_test.cpp)
add_zephyr_test(bloom_filter_test tests/bloom_filter_test.cpp)
add_zephyr_test(sstable_test tests/sstable_test.cpp)
add_zephyr_test(db_test tests/db_test.cpp)
add_zephyr_test(compaction_test tests/compaction_test.cpp)
add_zephyr_test(crash_recovery_test tests/crash_recovery_test.cpp)
add_zephyr_test(integration_test tests/integration_test.cpp)

target_compile_definitions(crash_recovery_test PRIVATE
    ZEPHYRKV_CRASH_HELPER_PATH="$<TARGET_FILE:crash_helper>"
)

find_program(BASH_EXECUTABLE bash)
find_program(VALGRIND_EXECUTABLE valgrind)
if(BASH_EXECUTABLE AND VALGRIND_EXECUTABLE)
    add_custom_target(memcheck
        COMMAND ${BASH_EXECUTABLE} ${PROJECT_SOURCE_DIR}/scripts/run_valgrind.sh
                ${PROJECT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/build_memcheck
        USES_TERMINAL
        COMMENT "Configure a non-ASan build and run Valgrind memcheck")
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Release")
    add_custom_target(perfcheck
        COMMAND $<TARGET_FILE:perf_acceptance>
        DEPENDS perf_acceptance
        USES_TERMINAL
        COMMENT "Run release-mode performance acceptance checks")
endif()
