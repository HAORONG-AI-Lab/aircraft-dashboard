#!/usr/bin/env bash
# Unified local CI runner — concise output & per-step logs in .ci-logs/ (AI-friendly)
# Usage:
#   ./scripts/ci.sh              # run all checks
#   ./scripts/ci.sh rust         # run only rust checks (fmt, clippy, test, ts-rs)
#   ./scripts/ci.sh cpp          # run only C++23 mqtt-uci-cpp build
#   ./scripts/ci.sh frontend     # run only frontend (build, lint)
#   ./scripts/ci.sh --json       # emit machine-readable JSON summary at the end
set -uo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

LOG_DIR="$ROOT_DIR/.ci-logs"
mkdir -p "$LOG_DIR"

JSON_MODE=0
TARGETS=()
for arg in "$@"; do
  case "$arg" in
    --json) JSON_MODE=1 ;;
    rust|cpp|frontend|all) TARGETS+=("$arg") ;;
    -h|--help)
      sed -n '2,8p' "$0"
      exit 0
      ;;
    *)
      echo "Unknown arg: $arg (expected: rust | cpp | frontend | all | --json)" >&2
      exit 2
      ;;
  esac
done

if [ "${#TARGETS[@]}" -eq 0 ] || printf '%s\n' "${TARGETS[@]}" | grep -qx 'all'; then
  TARGETS=(rust cpp frontend)
fi

want() {
  printf '%s\n' "${TARGETS[@]}" | grep -qx "$1"
}

PASSED=0
FAILED=0
RESULTS_TEXT=()
RESULTS_JSON=()

run_step() {
  local name="$1"
  local cmd="$2"
  local log="$LOG_DIR/${name}.log"
  local start_s end_s dur rc

  start_s=$(date +%s)
  bash -c "$cmd" >"$log" 2>&1
  rc=$?
  end_s=$(date +%s)
  dur=$((end_s - start_s))

  if [ "$rc" -eq 0 ]; then
    PASSED=$((PASSED + 1))
    RESULTS_TEXT+=("PASS  ${name} (${dur}s)")
    RESULTS_JSON+=("{\"step\":\"${name}\",\"status\":\"pass\",\"exit_code\":0,\"duration_s\":${dur},\"log\":\".ci-logs/${name}.log\"}")
  else
    FAILED=$((FAILED + 1))
    RESULTS_TEXT+=("FAIL  ${name} (${dur}s, exit=${rc}) -> .ci-logs/${name}.log")
    RESULTS_JSON+=("{\"step\":\"${name}\",\"status\":\"fail\",\"exit_code\":${rc},\"duration_s\":${dur},\"log\":\".ci-logs/${name}.log\"}")
    if [ "$JSON_MODE" -eq 0 ]; then
      echo "--- [FAIL] ${name} (last 40 lines of .ci-logs/${name}.log) ---"
      tail -n 40 "$log"
      echo "---------------------------------------------------------------"
    fi
  fi
}

if want rust; then
  run_step "rust-fmt"    "cargo fmt --all -- --check"
  run_step "rust-clippy" "cargo clippy --workspace --all-targets -- -D warnings"
  run_step "rust-test"   "cargo test --workspace"
  if [ -d .git ]; then
    run_step "ts-rs-sync" "test -z \"\$(git status --porcelain app/src/generated)\""
  fi
fi

if want cpp; then
  run_step "cpp-configure" "cmake -S services/mqtt-uci-cpp -B services/mqtt-uci-cpp/build -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS='-Werror'"
  run_step "cpp-build"     "cmake --build services/mqtt-uci-cpp/build -j"
  # Same toolchain as GitHub Actions (Ubuntu + g++-14 + glibc). Catches warnings that
  # Apple clang does not emit (e.g. -Wunused-result). Skipped on GitHub itself, where
  # the job already runs natively; set CI_SKIP_LINUX=1 to skip locally (not recommended).
  if [ -z "${GITHUB_ACTIONS:-}" ] && [ "${CI_SKIP_LINUX:-0}" != "1" ]; then
    run_step "cpp-linux" "docker info >/dev/null 2>&1 || { echo 'Docker is not running: start it, or set CI_SKIP_LINUX=1'; exit 1; }; \
      docker image inspect aircraft-ci-cpp >/dev/null 2>&1 || docker build -q -t aircraft-ci-cpp -f scripts/ci/cpp.Dockerfile scripts/ci; \
      docker run --rm -v \"$ROOT_DIR\":/src:ro aircraft-ci-cpp bash -c 'cmake -S services/mqtt-uci-cpp -B /tmp/b -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++-14 -DCMAKE_CXX_FLAGS=-Werror && cmake --build /tmp/b -j'"
  fi
fi

if want frontend; then
  run_step "fe-build" "pnpm --dir app build"
  run_step "fe-lint"  "pnpm --dir app lint"
fi

if [ "$JSON_MODE" -eq 1 ]; then
  joined=$(IFS=,; echo "${RESULTS_JSON[*]}")
  echo "{\"passed\":${PASSED},\"failed\":${FAILED},\"steps\":[${joined}]}"
else
  echo "=== CI Summary (${PASSED} passed, ${FAILED} failed) ==="
  printf '%s\n' "${RESULTS_TEXT[@]}"
fi

[ "$FAILED" -eq 0 ]
