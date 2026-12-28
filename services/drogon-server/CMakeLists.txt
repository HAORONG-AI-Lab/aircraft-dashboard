cmake_minimum_required(VERSION 3.20)
project(drogon-dashboard-server LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Drogon REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(MOSQUITTO REQUIRED IMPORTED_TARGET libmosquitto)

add_executable(drogon-dashboard-server
  src/main.cpp
  auth/UserStore.cpp
  controllers/ApiController.cpp
  controllers/AuthController.cpp
  controllers/ExternalApiController.cpp
  controllers/LogsController.cpp
  controllers/WsController.cpp
  filters/AuthFilter.cpp
  mqtt/MqttSubscriber.cpp
)

target_include_directories(drogon-dashboard-server PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/../aircraft-common-cpp/include
)

target_link_libraries(drogon-dashboard-server PRIVATE
  Drogon::Drogon
  SQLite3_lib
  OpenSSL::Crypto
  PkgConfig::MOSQUITTO
)

target_compile_options(drogon-dashboard-server PRIVATE
  -Wall
  -Wextra
  -Werror
  -Werror=old-style-cast
  -Wunused-result
)

include(CTest)
if(BUILD_TESTING)
  find_package(GTest REQUIRED)
  include(GoogleTest)

  add_executable(drogon_unit_tests
    auth/UserStore.cpp
    tests/unit/auth_utils_test.cpp
    tests/unit/topic_cache_test.cpp
    tests/unit/uci_publish_validator_test.cpp
    tests/unit/user_store_test.cpp
  )
  target_include_directories(drogon_unit_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../aircraft-common-cpp/include
  )
  target_link_libraries(drogon_unit_tests PRIVATE
    GTest::gtest_main
    SQLite3_lib
    OpenSSL::Crypto
  )
  target_compile_options(drogon_unit_tests PRIVATE
    -Wall
    -Wextra
    -Werror
    -Werror=old-style-cast
  )
  gtest_discover_tests(drogon_unit_tests)
endif()
