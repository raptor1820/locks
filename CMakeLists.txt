cmake_minimum_required(VERSION 3.20)
project(locks LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(LOCKS_BUILD_BENCHMARKS "Build benchmark executables" ON)
option(LOCKS_BUILD_EXAMPLES "Build example executables" ON)
option(LOCKS_BUILD_TESTS "Build unit tests" ON)
option(LOCKS_ENABLE_ASAN "Enable AddressSanitizer for built targets" OFF)
option(LOCKS_ENABLE_TSAN "Enable ThreadSanitizer for built targets" OFF)

if(LOCKS_ENABLE_ASAN AND LOCKS_ENABLE_TSAN)
  message(FATAL_ERROR "LOCKS_ENABLE_ASAN and LOCKS_ENABLE_TSAN are mutually exclusive.")
endif()

add_library(locks INTERFACE)
target_include_directories(
  locks
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

function(locks_enable_warnings target_name)
  if(MSVC)
    target_compile_options(${target_name} PRIVATE /W4 /permissive-)
  else()
    target_compile_options(
      ${target_name}
      PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -Wshadow
    )
  endif()
endfunction()

function(locks_enable_sanitizers target_name)
  if(NOT (LOCKS_ENABLE_ASAN OR LOCKS_ENABLE_TSAN))
    return()
  endif()

  if(MSVC)
    message(WARNING "Sanitizer flags are configured for Clang/GCC only.")
    return()
  endif()

  set(sanitize_flags "")
  if(LOCKS_ENABLE_ASAN)
    list(APPEND sanitize_flags -fsanitize=address -fno-omit-frame-pointer)
  endif()
  if(LOCKS_ENABLE_TSAN)
    list(APPEND sanitize_flags -fsanitize=thread -fno-omit-frame-pointer)
  endif()

  target_compile_options(${target_name} PRIVATE ${sanitize_flags})
  target_link_options(${target_name} PRIVATE ${sanitize_flags})
endfunction()

if(LOCKS_BUILD_BENCHMARKS)
  add_executable(queue_benchmark benchmarks/queue_benchmark.cpp)
  target_link_libraries(queue_benchmark PRIVATE locks)
  locks_enable_warnings(queue_benchmark)
  locks_enable_sanitizers(queue_benchmark)
endif()

if(LOCKS_BUILD_EXAMPLES)
  add_executable(parallel_merge_sort examples/parallel_merge_sort.cpp)
  target_link_libraries(parallel_merge_sort PRIVATE locks)
  locks_enable_warnings(parallel_merge_sort)
  locks_enable_sanitizers(parallel_merge_sort)
endif()

if(LOCKS_BUILD_TESTS)
  include(CTest)
  enable_testing()

  if(MSVC)
    set(_locks_use_system_gtest_default ON)
  else()
    set(_locks_use_system_gtest_default OFF)
  endif()
  option(
    LOCKS_USE_SYSTEM_GTEST
    "Use an installed GoogleTest package instead of fetching googletest source"
    ${_locks_use_system_gtest_default}
  )

  # Default to vendored googletest on non-MSVC to avoid WSL/Linux picking
  # Windows Conda package configs (.lib) and failing at link time.
  set(_locks_need_fetch_gtest TRUE)
  if(LOCKS_USE_SYSTEM_GTEST)
    # Avoid picking Windows GTest package configs in Linux/WSL builds.
    # CMake's FindGTest module can still internally probe config packages.
    # Keeping this opt-in prevents cross-toolchain contamination by default.
    if(MSVC)
      find_package(GTest CONFIG QUIET)
    else()
      find_package(GTest MODULE QUIET)
    endif()
    if(GTest_FOUND)
      set(_locks_need_fetch_gtest FALSE)
    endif()
  endif()

  if(_locks_need_fetch_gtest)
    unset(GTest_DIR CACHE)
    unset(GTest_ROOT CACHE)
  endif()

  if(_locks_need_fetch_gtest)
    include(FetchContent)
    FetchContent_Declare(
      googletest
      URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    if(MSVC)
      set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    endif()
    FetchContent_MakeAvailable(googletest)
  endif()

  add_executable(
    mpmc_queue_tests
    tests/test_mpmc_queue.cpp
    tests/test_thread_pool.cpp
  )
  target_link_libraries(mpmc_queue_tests PRIVATE locks GTest::gtest_main)
  locks_enable_warnings(mpmc_queue_tests)
  locks_enable_sanitizers(mpmc_queue_tests)

  include(GoogleTest)
  gtest_discover_tests(mpmc_queue_tests)
endif()
