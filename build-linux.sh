#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
game_dir="${1:-$root/extracted}"
if [[ ! -f "$game_dir/default.xbe" ]]; then
    echo "Provide your extracted USA retail disc directory: $0 /path/to/extracted" >&2
    exit 2
fi
game_dir="$(cd -- "$game_dir" && pwd)"
build="${PD_LINUX_BUILD:-$root/pd-game-v2/build-linux}"
for tool in python3 cmake pkg-config cc; do
    command -v "$tool" >/dev/null || { echo "Missing dependency: $tool" >&2; exit 2; }
done
python3 - "$game_dir/default.xbe" <<'PY'
import sys, hashlib
with open(sys.argv[1], 'rb') as f:
    digest = hashlib.file_digest(f, 'sha256').hexdigest()
if digest != 'fbac4829a44f87a2399e623e2d6347c54839184efd6dce7307deb52391f9b910':
    raise SystemExit('Unsupported default.xbe revision: ' + digest)
try:
    import capstone
except ImportError:
    raise SystemExit('Install Capstone in your Python environment: pip install capstone==5.0.9')
PY
python3 "$root/tools/pipeline/pd_pipeline.py" --xbe "$game_dir/default.xbe" \
    --work "$build/analysis" --gen "$root/pd-game-v2/src/recomp/gen" --if-stale
cmake -S "$root/pd-game-v2" -B "$build" -DCMAKE_BUILD_TYPE=Release -DPD_POSIX_SMOKE=OFF
cmake --build "$build" --parallel "${PD_JOBS:-$(getconf _NPROCESSORS_ONLN)}"
echo "Run: $build/pd_recomp --game-dir $game_dir"
