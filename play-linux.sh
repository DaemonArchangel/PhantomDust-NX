#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
game_dir="${1:-$root/extracted}"
if [[ $# -gt 0 ]]; then shift; fi
build="${PD_LINUX_BUILD:-$root/pd-game-v2/build-linux}"
logs="${XDG_STATE_HOME:-$HOME/.local/state}/phantomdust"
mkdir -p "$logs"
exec "$build/pd_recomp" --game-dir "$game_dir" "$@" > >(tee "$logs/latest.out") 2> >(tee "$logs/latest.err" >&2)
