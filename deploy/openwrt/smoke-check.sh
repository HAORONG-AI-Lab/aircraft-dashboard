#!/usr/bin/env bash
set -euo pipefail

# Post-deploy smoke check for Raspberry Pi 4B (OpenWrt 25.12.7)
# Usage: ./deploy/openwrt/smoke-check.sh [host] [scheme]
HOST="${1:-192.168.1.1}"
SCHEME="${2:-https}"
BASE="${SCHEME}://${HOST}:3000"

echo "==> Running smoke checks against $BASE ..."

HEALTH=""
for _ in $(seq 1 15); do
  if HEALTH="$(curl -sf -m 3 "$BASE/api/health" 2>/dev/null)"; then
    if echo "$HEALTH" | grep -q '"mqtt_connected":true'; then
      break
    fi
  fi
  sleep 1
done

if ! echo "$HEALTH" | grep -q '"status":"ok"'; then
  echo "FAIL  /api/health did not return status=ok: ${HEALTH:-<empty>}" >&2
  exit 1
fi
if ! echo "$HEALTH" | grep -q '"mqtt_connected":true'; then
  echo "FAIL  /api/health mqtt_connected is not true: $HEALTH" >&2
  exit 1
fi
echo "PASS  /api/health ($HEALTH)"

check_status() {
  local label="$1"
  local expected="$2"
  shift 2
  local code
  code="$(curl -sS -m 3 -o /dev/null -w "%{http_code}" "$@")"
  if [[ "$code" != "$expected" ]]; then
    echo "FAIL  $label (expected HTTP $expected, got $code)" >&2
    exit 1
  fi
  echo "PASS  $label (HTTP $code)"
}

check_status "GET /" "200" "$BASE/"
check_status "unauth GET /api/uci/wireless" "401" "$BASE/api/uci/wireless"
check_status "unauth GET /api/logs" "401" "$BASE/api/logs"
check_status "unauth PATCH /api/uci/system/system" "401" \
  -X PATCH -H "Content-Type: application/json" -d '{"options":{}}' "$BASE/api/uci/system/system"

if nc -z -w 2 "$HOST" 1883 2>/dev/null; then
  echo "FAIL  LAN port 1883 is reachable (mosquitto must be loopback-only)" >&2
  exit 1
fi
echo "PASS  LAN port 1883 refused (loopback-only)"

echo "==> Smoke checks PASSED."
