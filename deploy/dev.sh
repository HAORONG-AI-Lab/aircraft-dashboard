#!/usr/bin/env bash
set -euo pipefail

# Local macOS dev runner:
# 1. Builds both Rust binaries once (avoids Cargo lock contention)
# 2. Starts local mosquitto if port 1883 is not already listening
# 3. Launches dashboard-server, a429-sim, and C++23 mqtt-uci-server
# 4. Waits for :3000/api/health, then starts Vite 8 dev server
ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT_DIR"

trap 'kill $(jobs -p) 2>/dev/null || true' EXIT

echo "==> Building Rust binaries (dashboard-server, a429-sim)..."
cargo build -p dashboard-server -p a429-sim

if ! nc -z 127.0.0.1 1883 2>/dev/null; then
  if command -v mosquitto >/dev/null 2>&1; then
    echo "==> Starting local mosquitto broker on :1883 ..."
    mosquitto -p 1883 &
    sleep 0.5
  elif [ -x "/opt/homebrew/sbin/mosquitto" ]; then
    echo "==> Starting Homebrew mosquitto broker on :1883 ..."
    /opt/homebrew/sbin/mosquitto -p 1883 &
    sleep 0.5
  fi
fi

echo "==> Starting Rust dashboard-server on :3000 ..."
./target/debug/dashboard-server &

echo "==> Starting Rust a429-sim (10Hz) ..."
./target/debug/a429-sim &

if [ -x "./services/mqtt-uci-cpp/build/mqtt-uci-server" ]; then
  echo "==> Starting C++23 mqtt-uci-server ..."
  ./services/mqtt-uci-cpp/build/mqtt-uci-server --uci-dir ./data/uci --backup-dir ./data/uci_backup &
fi

for _ in $(seq 1 30); do
  if curl -sf http://127.0.0.1:3000/api/health >/dev/null 2>&1; then
    break
  fi
  sleep 0.2
done

APP_DIR="${APP_DIR:-../aircraft-dashboard-app}"
if [[ -d "$APP_DIR" && -f "$APP_DIR/package.json" ]]; then
  echo "==> Starting Vite 8 frontend from $APP_DIR on :5173 ..."
  (cd "$APP_DIR" && pnpm dev)
else
  echo "==> Backend running on http://127.0.0.1:3000 ($APP_DIR not found; start frontend separately)."
  wait
fi
