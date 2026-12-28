#!/usr/bin/env bash
set -euo pipefail

# Deploy binaries, static UI, optional TLS cert/key, and OpenWrt procd init scripts to Raspberry Pi 4B
# Usage: ./deploy/openwrt/deploy.sh root@192.168.1.1

TARGET="${1:-root@192.168.1.1}"
APP_DIR="${APP_DIR:-../aircraft-dashboard-app}"
TLS_DIR="${TLS_DIR:-$HOME/.config/aircraft-dashboard/tls}"
ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT_DIR"

echo "==> Deploying to $TARGET ..."
ssh "$TARGET" "
  for s in dashboard-server cmd-runner log-collector a429-sim mqtt-uci-server; do
    [ -x /etc/init.d/\$s ] && /etc/init.d/\$s stop || true
  done
  sleep 1
  rm -f /usr/bin/dashboard-server /usr/bin/cmd-runner /usr/bin/log-collector /usr/bin/a429-sim /usr/bin/mqtt-uci-server
  mkdir -p /www/aircraft-dashboard /etc/aircraft-dashboard/db /etc/aircraft-dashboard/uci_backup /etc/aircraft-dashboard/tls /etc/aircraft-dashboard/logs
  rm -rf /www/aircraft-dashboard/*
"

scp -O target/aarch64-unknown-linux-musl/release/dashboard-server "$TARGET:/usr/bin/dashboard-server"
scp -O target/aarch64-unknown-linux-musl/release/a429-sim "$TARGET:/usr/bin/a429-sim"
scp -O target/aarch64-unknown-linux-musl/release/cmd-runner "$TARGET:/usr/bin/cmd-runner"
scp -O target/aarch64-unknown-linux-musl/release/log-collector "$TARGET:/usr/bin/log-collector"
scp -O services/mqtt-uci-cpp/build-openwrt/mqtt-uci-server "$TARGET:/usr/bin/mqtt-uci-server"
if [[ -d "$APP_DIR/dist" ]]; then
  scp -O -r "$APP_DIR/dist/"* "$TARGET:/www/aircraft-dashboard/"
else
  echo "==> Warning: $APP_DIR/dist not found; skipping static UI upload."
fi

SCHEME="http"
if [[ -f "$TLS_DIR/cert.pem" && -f "$TLS_DIR/key.pem" ]]; then
  echo "==> Deploying TLS certificate and key from $TLS_DIR ..."
  scp -O "$TLS_DIR/cert.pem" "$TLS_DIR/key.pem" "$TARGET:/etc/aircraft-dashboard/tls/"
  ssh "$TARGET" "chmod 644 /etc/aircraft-dashboard/tls/cert.pem && chmod 600 /etc/aircraft-dashboard/tls/key.pem"
  SCHEME="https"
fi

scp -O deploy/openwrt/mosquitto.conf "$TARGET:/etc/mosquitto/mosquitto.conf"
scp -O deploy/openwrt/mqtt-uci-server.init "$TARGET:/etc/init.d/mqtt-uci-server"
scp -O deploy/openwrt/a429-sim.init "$TARGET:/etc/init.d/a429-sim"
scp -O deploy/openwrt/cmd-runner.init "$TARGET:/etc/init.d/cmd-runner"
scp -O deploy/openwrt/log-collector.init "$TARGET:/etc/init.d/log-collector"
scp -O deploy/openwrt/dashboard-server.init "$TARGET:/etc/init.d/dashboard-server"

ssh "$TARGET" "
  chmod +x /usr/bin/dashboard-server /usr/bin/a429-sim /usr/bin/cmd-runner /usr/bin/log-collector /usr/bin/mqtt-uci-server \
           /etc/init.d/mqtt-uci-server /etc/init.d/a429-sim /etc/init.d/cmd-runner /etc/init.d/log-collector /etc/init.d/dashboard-server
  /etc/init.d/mosquitto enable && /etc/init.d/mosquitto restart
  sleep 1
  /etc/init.d/mqtt-uci-server enable && /etc/init.d/mqtt-uci-server restart
  /etc/init.d/a429-sim enable && /etc/init.d/a429-sim restart
  /etc/init.d/cmd-runner enable && /etc/init.d/cmd-runner restart
  /etc/init.d/log-collector enable && /etc/init.d/log-collector restart
  /etc/init.d/dashboard-server enable && /etc/init.d/dashboard-server restart
"
"$ROOT_DIR/deploy/openwrt/smoke-check.sh" "${TARGET#*@}" "$SCHEME"
echo "==> Done! Open ${SCHEME}://${TARGET#*@}:3000"
