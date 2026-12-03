#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 TOSSI Foundation
# SPDX-License-Identifier: Apache-2.0

set -euo pipefail
cd "$(dirname "$0")/../.."

MODEL="${1:-}"
if [[ -z "$MODEL" || ! -f "$MODEL" ]]; then
  echo "usage: bash ml/analysis/bench_attention_rollout.sh <path/to/model.model> [reps]" >&2
  exit 1
fi

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

g++ -std=c++17 -O3 -DNDEBUG -march=native -I. -o "$TMP/bench" ml/analysis/bench_attention_rollout.cpp
"$TMP/bench" "$MODEL" "${2:-200}"
