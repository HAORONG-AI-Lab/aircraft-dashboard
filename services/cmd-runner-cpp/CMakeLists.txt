cmake_minimum_required(VERSION 3.20)
project(cmd-runner-cpp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(MOSQUITTO REQUIRED IMPORTED_TARGET libmosquitto)
pkg_check_modules(JSONCPP REQUIRED IMPORTED_TARGET jsoncpp)

add_executable(cmd-runner-cpp
  src/main.cpp
  src/executor.cpp
)

target_include_directories(cmd-runner-cpp PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/../aircraft-common-cpp/include
)

target_link_libraries(cmd-runner-cpp PRIVATE
  PkgConfig::MOSQUITTO
  PkgConfig::JSONCPP
)

target_compile_options(cmd-runner-cpp PRIVATE
  -Wall
  -Wextra
  -Werror
  -Werror=old-style-cast
)

include(CTest)
if(BUILD_TESTING)
  find_package(GTest REQUIRED)
  include(GoogleTest)

  add_executable(cmd_runner_tests
    src/executor.cpp
    tests/executor_test.cpp
  )
  target_include_directories(cmd_runner_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_link_libraries(cmd_runner_tests PRIVATE
    GTest::gtest_main
  )
  target_compile_options(cmd_runner_tests PRIVATE
    -Wall
    -Wextra
    -Werror
    -Werror=old-style-cast
  )
  gtest_discover_tests(cmd_runner_tests)
endif()
