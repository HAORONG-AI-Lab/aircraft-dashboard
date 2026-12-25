#!/usr/bin/env bash
# Build mqtt-uci-cpp with GCC 14 + glibc (same as GitHub Actions) inside Docker.
# Docker/OrbStack is started on demand and stopped again afterwards, so nothing
# stays resident in memory between checks. Anything already running is left alone.
set -uo pipefail
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
IMAGE="aircraft-ci-cpp"
STARTED_BY_US=0

if ! docker info >/dev/null 2>&1; then
  if command -v orbctl >/dev/null 2>&1; then
    echo "Starting OrbStack for the Linux C++ check..."
    orbctl start >/dev/null 2>&1 && STARTED_BY_US=1
  fi
  if ! docker info >/dev/null 2>&1; then
    echo "Docker is not available. Install OrbStack (brew install --cask orbstack) or set CI_SKIP_LINUX=1 to skip."
    exit 1
  fi
fi

stop_if_started() {
  if [ "$STARTED_BY_US" -eq 1 ]; then
    echo "Stopping OrbStack (started by this script)..."
    orbctl stop >/dev/null 2>&1 || true
  fi
}
trap stop_if_started EXIT

docker image inspect "$IMAGE" >/dev/null 2>&1 \
  || docker build -q -t "$IMAGE" -f "$ROOT_DIR/scripts/ci/cpp.Dockerfile" "$ROOT_DIR/scripts/ci" >/dev/null || exit 1

docker run --rm -v "$ROOT_DIR":/src:ro "$IMAGE" bash -c '
  cmake -S services/mqtt-uci-cpp -B /tmp/b -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_CXX_COMPILER=g++-14 -DCMAKE_CXX_FLAGS=-Werror \
    && cmake --build /tmp/b -j'
