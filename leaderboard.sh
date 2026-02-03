#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

"${SCRIPT_DIR}/build/leaderboard" "${SCRIPT_DIR}/plans.json" "BENCHMARK_RUNTIME.txt"
