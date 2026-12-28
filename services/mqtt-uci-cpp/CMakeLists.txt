cmake_minimum_required(VERSION 3.20)
project(mqtt_uci_server VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Locate libmosquitto (Homebrew on macOS or system/OpenWrt sysroot on Linux)
find_path(MOSQUITTO_INCLUDE_DIR mosquitto.h
    HINTS /opt/homebrew/include /usr/local/include /usr/include
)
find_library(MOSQUITTO_LIBRARY mosquitto
    HINTS /opt/homebrew/lib /usr/local/lib /usr/lib
)

if(NOT MOSQUITTO_INCLUDE_DIR OR NOT MOSQUITTO_LIBRARY)
    message(FATAL_ERROR "libmosquitto not found. On macOS: brew install mosquitto; on OpenWrt: opkg install libmosquitto-nossl")
endif()

add_executable(mqtt-uci-server
    src/main.cpp
    src/uci.cpp
)

target_include_directories(mqtt-uci-server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${MOSQUITTO_INCLUDE_DIR}
)

target_link_libraries(mqtt-uci-server PRIVATE
    ${MOSQUITTO_LIBRARY}
    pthread
)

target_compile_options(mqtt-uci-server PRIVATE -Wall -Wextra -Wpedantic -Werror)
