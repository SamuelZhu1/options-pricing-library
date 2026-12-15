cmake_minimum_required(VERSION 3.20)
project(options_pricing_library CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(OPL_BUILD_TESTS "Build GoogleTest tests" ON)
option(OPL_BUILD_PYTHON "Build the pyopl Python module" OFF)
option(OPL_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

add_library(opl INTERFACE)
target_include_directories(opl INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(opl INTERFACE -Wall -Wextra)
if(OPL_SANITIZE)
  target_compile_options(opl INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(opl INTERFACE -fsanitize=address,undefined)
endif()

add_executable(bench bench/bench.cpp)
target_link_libraries(bench PRIVATE opl)

add_executable(price_cli bench/price_cli.cpp)
target_link_libraries(price_cli PRIVATE opl)

if(OPL_BUILD_TESTS)
  find_package(GTest QUIET)
  if(NOT GTest_FOUND)
    include(FetchContent)
    FetchContent_Declare(googletest
      URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)
  endif()
  enable_testing()
  add_executable(opl_tests
    tests/test_bs.cpp tests/test_aad.cpp tests/test_fd.cpp tests/test_tree.cpp tests/test_mc.cpp tests/test_iv.cpp)
  target_link_libraries(opl_tests PRIVATE opl GTest::gtest_main)
  include(GoogleTest)
  gtest_discover_tests(opl_tests)
endif()

if(OPL_BUILD_PYTHON)
  find_package(Python COMPONENTS Interpreter Development.Module REQUIRED)
  execute_process(COMMAND ${Python_EXECUTABLE} -m pybind11 --cmakedir OUTPUT_VARIABLE pybind11_DIR OUTPUT_STRIP_TRAILING_WHITESPACE)
  find_package(pybind11 CONFIG REQUIRED)
  pybind11_add_module(pyopl python/bindings.cpp)
  target_link_libraries(pyopl PRIVATE opl)
endif()
