cmake_minimum_required(VERSION 3.20)
project(app-manager-cpp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(MOSQUITTO REQUIRED IMPORTED_TARGET libmosquitto)
pkg_check_modules(JSONCPP REQUIRED IMPORTED_TARGET jsoncpp)

add_executable(app-manager-cpp
  src/main.cpp
  src/policy.cpp
)

target_include_directories(app-manager-cpp PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/../aircraft-common-cpp/include
)

target_link_libraries(app-manager-cpp PRIVATE
  PkgConfig::MOSQUITTO
  PkgConfig::JSONCPP
)

target_compile_options(app-manager-cpp PRIVATE
  -Wall
  -Wextra
  -Werror
  -Werror=old-style-cast
)

include(CTest)
if(BUILD_TESTING)
  find_package(GTest REQUIRED)
  include(GoogleTest)

  add_executable(app_manager_tests
    src/policy.cpp
    tests/policy_test.cpp
  )
  target_include_directories(app_manager_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../aircraft-common-cpp/include
  )
  target_link_libraries(app_manager_tests PRIVATE
    GTest::gtest_main
  )
  target_compile_options(app_manager_tests PRIVATE
    -Wall
    -Wextra
    -Werror
    -Werror=old-style-cast
  )
  gtest_discover_tests(app_manager_tests)
endif()
