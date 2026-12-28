#!/usr/bin/env bash
set -euo pipefail

# Cross-compile Rust and C++23 daemons for Raspberry Pi 4B OpenWrt (ARM64 musl)
# Prerequisite on macOS:
#   brew install zig
#   cargo install cargo-zigbuild
#   rustup target add aarch64-unknown-linux-musl

ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT_DIR"

echo "==> Building static Rust binaries for OpenWrt ARM64 (aarch64-unknown-linux-musl)..."
cargo zigbuild --release --target aarch64-unknown-linux-musl -p a429-sim -p cmd-runner -p dashboard-server -p log-collector

LLVM_STRIP="${LLVM_STRIP:-/opt/homebrew/opt/llvm@22/bin/llvm-strip}"
if [[ -x "$LLVM_STRIP" ]]; then
  echo "==> Stripping Linux ELF Rust binaries with $LLVM_STRIP..."
  "$LLVM_STRIP" --strip-unneeded \
    target/aarch64-unknown-linux-musl/release/dashboard-server \
    target/aarch64-unknown-linux-musl/release/a429-sim \
    target/aarch64-unknown-linux-musl/release/cmd-runner \
    target/aarch64-unknown-linux-musl/release/log-collector
fi

MOSQUITTO_INCLUDE_DIR="${MOSQUITTO_INCLUDE_DIR:-/opt/homebrew/include}"
CPP_BUILD_DIR="services/mqtt-uci-cpp/build-openwrt"
mkdir -p "$CPP_BUILD_DIR"

# OpenWrt packages run `sstrip`, removing ELF section headers that `ld.lld` requires at link time.
# Generate a minimal link-time stub exporting only the symbols referenced by mqtt-uci-cpp with
# SONAME=libmosquitto.so.1; at runtime OpenWrt resolves libmosquitto.so.1 via PT_DYNAMIC.
cat > "$CPP_BUILD_DIR/libmosquitto_stub.c" <<'EOF'
void mosquitto_lib_init(void) {}
void mosquitto_lib_cleanup(void) {}
void mosquitto_new(void) {}
void mosquitto_destroy(void) {}
void mosquitto_will_set(void) {}
void mosquitto_connect_callback_set(void) {}
void mosquitto_message_callback_set(void) {}
void mosquitto_connect_async(void) {}
void mosquitto_loop_start(void) {}
void mosquitto_loop_stop(void) {}
void mosquitto_disconnect(void) {}
void mosquitto_subscribe(void) {}
void mosquitto_publish(void) {}
EOF

echo "==> Building link-time libmosquitto.so.1 stub..."
zig cc -target aarch64-linux-musl -shared -Wl,-soname,libmosquitto.so.1 \
  "$CPP_BUILD_DIR/libmosquitto_stub.c" \
  -o "$CPP_BUILD_DIR/libmosquitto.so"

echo "==> Building C++23 mqtt-uci-server for OpenWrt ARM64 (aarch64-linux-musl)..."
zig c++ -target aarch64-linux-musl -std=c++23 -O2 -s \
  -Wall -Wextra -Wpedantic \
  -Iservices/mqtt-uci-cpp/src \
  -I"$MOSQUITTO_INCLUDE_DIR" \
  services/mqtt-uci-cpp/src/main.cpp \
  services/mqtt-uci-cpp/src/uci.cpp \
  -L"$CPP_BUILD_DIR" \
  -lmosquitto -lpthread \
  -o "$CPP_BUILD_DIR/mqtt-uci-server"

APP_DIR="${APP_DIR:-../aircraft-dashboard-app}"
if [[ -d "$APP_DIR" && -f "$APP_DIR/package.json" ]]; then
  echo "==> Building frontend static assets from $APP_DIR (Vite+ / Rolldown)..."
  (cd "$APP_DIR" && pnpm build)
else
  echo "==> Skipping frontend build ($APP_DIR not found; set APP_DIR=/path/to/aircraft-dashboard-app to include)."
fi

echo "==> Build outputs:"
echo "  - target/aarch64-unknown-linux-musl/release/dashboard-server"
echo "  - target/aarch64-unknown-linux-musl/release/a429-sim"
echo "  - target/aarch64-unknown-linux-musl/release/cmd-runner"
echo "  - target/aarch64-unknown-linux-musl/release/log-collector"
echo "  - services/mqtt-uci-cpp/build-openwrt/mqtt-uci-server"
[[ -d "$APP_DIR/dist" ]] && echo "  - $APP_DIR/dist/"
