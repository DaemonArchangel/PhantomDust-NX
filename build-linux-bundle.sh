#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
if [[ $# -lt 2 ]]; then
    echo "Usage: $0 /path/to/unpacked-dev-bundle /path/to/extracted" >&2
    exit 2
fi
bundle="$(cd -- "$1" && pwd)"
game="$(cd -- "$2" && pwd)"
work="${PD_LINUX_BUILD:-$root/pd-game-v2/build-linux}"
[[ -f "$bundle/main_posix.o" && -f "$game/default.xbe" ]] || { echo "Missing bundle or default.xbe" >&2; exit 2; }
if [[ "$(cat "$bundle/source-commit.txt")" != "$(git -C "$root" rev-parse HEAD)" ]]; then
    echo "Bundle and source commits differ. Check out the commit in source-commit.txt." >&2
    exit 2
fi
mkdir -p "$work"
python3 -m venv "$work/venv"
"$work/venv/bin/python" -m pip install --no-index --find-links "$bundle/python" capstone==5.0.9
python="$work/venv/bin/python"
"$python" - "$game/default.xbe" <<'PY'
import sys, hashlib
with open(sys.argv[1], 'rb') as f:
    if hashlib.sha256(f.read()).hexdigest() != 'fbac4829a44f87a2399e623e2d6347c54839184efd6dce7307deb52391f9b910':
        raise SystemExit('Unsupported retail XBE revision')
PY
gen="$root/pd-game-v2/src/recomp/gen"
"$python" "$root/tools/pipeline/pd_pipeline.py" --xbe "$game/default.xbe" --work "$work/analysis" --gen "$gen" --if-stale
mkdir -p "$work/obj"
# Stale object files from a previous translation must not enter the link.
rm -f "$work/obj/"*.o
export PD_BUNDLE_CC="${CC:-cc}" PD_BUNDLE_OPT="${PD_OPT:--O1}" PD_BUNDLE_ROOT="$root" PD_BUNDLE_WORK="$work"
printf '%s\0' "$gen"/*.c "$root/pd-game-v2/src/recomp_manual.c" | xargs -0 -n1 -P "${PD_JOBS:-$(getconf _NPROCESSORS_ONLN)}" bash -c '
    f="$1"
    "$PD_BUNDLE_CC" -std=gnu11 "$PD_BUNDLE_OPT" -DRECOMP_ABI_CHECK -I "$PD_BUNDLE_ROOT/xboxrecomp/src" -I "$PD_BUNDLE_ROOT/pd-game-v2/src/recomp" -I "$PD_BUNDLE_ROOT/pd-game-v2/src/recomp/gen" -c "$f" -o "$PD_BUNDLE_WORK/obj/$(basename "${f%.c}").o"
' _
"${CC:-cc}" -o "$work/pd_recomp" "$bundle/main_posix.o" "$work/obj/"*.o \
    -Wl,--start-group "$bundle/lib/"*.a -Wl,--end-group \
    -l:libSDL2-2.0.so.0 -l:libepoxy.so.0 -l:libcrypto.so.3 -lm -ldl -pthread
echo "Native ELF built: $work/pd_recomp"
