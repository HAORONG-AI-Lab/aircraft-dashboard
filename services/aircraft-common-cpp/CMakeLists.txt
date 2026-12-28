cmake_minimum_required(VERSION 3.20)
project(aircraft-common-cpp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(OpenSSL REQUIRED)

add_library(aircraft_common STATIC
  src/log_crypto.cpp
)

target_include_directories(aircraft_common PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(aircraft_common PUBLIC
  OpenSSL::Crypto
)

target_compile_options(aircraft_common PRIVATE
  -Wall
  -Wextra
  -Werror
  -Werror=old-style-cast
)

include(CTest)
if(BUILD_TESTING)
  find_package(GTest REQUIRED)
  include(GoogleTest)

  add_executable(aircraft_common_tests
    tests/common_test.cpp
  )
  target_link_libraries(aircraft_common_tests PRIVATE
    aircraft_common
    GTest::gtest_main
  )
  target_compile_options(aircraft_common_tests PRIVATE
    -Wall
    -Wextra
    -Werror
    -Werror=old-style-cast
  )
  gtest_discover_tests(aircraft_common_tests)
endif()
