#!/usr/bin/env bash
# Unified local CI runner — concise output & per-step logs in .ci-logs/ (AI-friendly)
# Usage:
#   ./scripts/ci.sh              # run all checks (rust, cpp)
#   ./scripts/ci.sh --changed    # run only checks matching changed files
#   ./scripts/ci.sh rust         # run only rust checks (fmt, clippy, test, ts-rs)
#   ./scripts/ci.sh cpp          # run only C++23 mqtt-uci-cpp build
#   ./scripts/ci.sh --json       # emit machine-readable JSON summary at the end
set -uo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

LOG_DIR="$ROOT_DIR/.ci-logs"
mkdir -p "$LOG_DIR"

JSON_MODE=0
CHANGED_MODE=0
TARGETS=()
for arg in "$@"; do
  case "$arg" in
    --json) JSON_MODE=1 ;;
    --changed) CHANGED_MODE=1 ;;
    rust|cpp|frontend|all) TARGETS+=("$arg") ;;
    -h|--help)
      sed -n '2,9p' "$0"
      exit 0
      ;;
    *)
      echo "Unknown arg: $arg (expected: rust | cpp | frontend | all | --changed | --json)" >&2
      exit 2
      ;;
  esac
done

detect_changed_targets() {
  local files=""
  if git rev-parse --verify origin/main >/dev/null 2>&1; then
    files="$(git diff --name-only origin/main...HEAD 2>/dev/null || true)"
  fi
  files="$(printf '%s\n%s\n%s\n' "$files" "$(git diff --name-only 2>/dev/null || true)" "$(git ls-files --others --exclude-standard 2>/dev/null || true)" | sed '/^$/d' | sort -u)"
  if [ -z "$files" ]; then
    echo ""
    return
  fi
  local need_rust=0 need_cpp=0
  while IFS= read -r f; do
    case "$f" in
      crates/*|contracts/*|Cargo.toml|Cargo.lock|rust-toolchain.toml) need_rust=1 ;;
      services/mqtt-uci-cpp/*) need_cpp=1 ;;
      scripts/*|.github/*) need_rust=1; need_cpp=1 ;;
    esac
  done <<< "$files"
  local out=()
  [ "$need_rust" -eq 1 ] && out+=(rust)
  [ "$need_cpp" -eq 1 ] && out+=(cpp)
  if [ "${#out[@]}" -eq 0 ]; then
    echo ""
    return
  fi
  printf '%s\n' "${out[*]}"
}

if [ "$CHANGED_MODE" -eq 1 ] && [ "${#TARGETS[@]}" -eq 0 ]; then
  detected="$(detect_changed_targets)"
  if [ -z "$detected" ]; then
    if [ "$JSON_MODE" -eq 1 ]; then
      echo '{"passed":0,"failed":0,"skipped":"no relevant code changes","steps":[]}'
    else
      echo "=== CI Summary: skipped (no Rust/C++ code changes) ==="
    fi
    exit 0
  fi
  read -r -a TARGETS <<< "$detected"
elif [ "${#TARGETS[@]}" -eq 0 ] || printf '%s\n' "${TARGETS[@]}" | grep -qx 'all'; then
  TARGETS=(rust cpp)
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
    run_step "ts-rs-sync" "test -z \"\$(git status --porcelain contracts)\""
  fi
fi

if want cpp; then
  run_step "cpp-configure" "cmake -S services/mqtt-uci-cpp -B services/mqtt-uci-cpp/build -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS='-Werror'"
  run_step "cpp-build"     "cmake --build services/mqtt-uci-cpp/build -j"
  # Same toolchain as GitHub Actions (Ubuntu + g++-14 + glibc). Catches warnings that
  # Apple clang does not emit (e.g. -Wunused-result). Skipped on GitHub itself, where
  # the job already runs natively; Docker is started on demand and stopped afterwards.
  # Set CI_SKIP_LINUX=1 to skip locally (not recommended).
  if [ -z "${GITHUB_ACTIONS:-}" ] && [ "${CI_SKIP_LINUX:-0}" != "1" ]; then
    run_step "cpp-linux" "bash scripts/ci/cpp-linux.sh"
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
