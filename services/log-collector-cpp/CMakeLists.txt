cmake_minimum_required(VERSION 3.20)
project(log-collector-cpp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(MOSQUITTO REQUIRED IMPORTED_TARGET libmosquitto)
pkg_check_modules(JSONCPP REQUIRED IMPORTED_TARGET jsoncpp)

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../aircraft-common-cpp
                 ${CMAKE_CURRENT_BINARY_DIR}/aircraft-common-cpp)

add_executable(log-collector-cpp
  src/main.cpp
)

target_link_libraries(log-collector-cpp PRIVATE
  aircraft_common
  PkgConfig::MOSQUITTO
  PkgConfig::JSONCPP
)

target_compile_options(log-collector-cpp PRIVATE
  -Wall
  -Wextra
  -Werror
  -Werror=old-style-cast
)

include(CTest)
if(BUILD_TESTING)
  find_package(GTest REQUIRED)
  include(GoogleTest)

  add_executable(log_collector_tests
    tests/log_collector_test.cpp
  )
  target_link_libraries(log_collector_tests PRIVATE
    aircraft_common
    GTest::gtest_main
  )
  target_compile_options(log_collector_tests PRIVATE
    -Wall
    -Wextra
    -Werror
    -Werror=old-style-cast
  )
  gtest_discover_tests(log_collector_tests)
endif()
