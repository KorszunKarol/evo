#!/usr/bin/env bash
# Stage game/ into C:\dev\evolution-look and run the capture rig in Forward+ on the
# real GPU. Output lands in /mnt/c/dev/evolution-look/out/<run>.
#   look_bench_from_wsl.sh import      stage + re-import (first run, new class_name, new assets)
#   look_bench_from_wsl.sh RUN_NAME    stage + render; EVOL_CAPTURE_* vars are forwarded
set -euo pipefail
repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
stage=/mnt/c/dev/evolution-look
mkdir -p "$stage/game" "$stage/out"
# Native imports stay in the stage's own .godot; .import descriptors come from the repo.
rsync -a --delete --exclude='.godot' --exclude='*.so' --exclude='*.ilk' --exclude='*.pdb' \
    "$repo_root/game/" "$stage/game/"
# The editor binary loads the debug descriptor entry; the release ABI is compatible.
cp "$stage/game/addons/evolution_sim/evolution_sim.windows.template_release.x86_64.dll" \
    "$stage/game/addons/evolution_sim/evolution_sim.windows.template_debug.x86_64.dll"
sed "s/\r\?$/\r/" "$repo_root/tools/windows/look_bench.bat" > "$stage/look_bench.bat"
cd /mnt/c
if [[ "${1:-}" == "import" ]]; then
    cmd.exe /d /c 'C:\dev\evolution-look\look_bench.bat' import || true
    grep -E "SCRIPT ERROR|SHADER ERROR|^ERROR" "$stage/import.log" | head -20 || true
    exit 0
fi
run="${1:?usage: look_bench_from_wsl.sh import|RUN_NAME [godot args]}"
shift
out="$stage/out/$run"
rm -rf "$out"
mkdir -p "$out"
export EVOL_CAPTURE_DIR="$out"
vars="EVOL_CAPTURE_DIR/p"
for v in EVOL_CAPTURE_WARMUP EVOL_CAPTURE_CLIP EVOL_CAPTURE_PHASES EVOL_CAPTURE_SHOTS EVOL_CAPTURE_MASK \
         EVOL_CAPTURE_RES EVOL_CAPTURE_PERF EVOL_CAPTURE_DIRECTOR EVOL_VIEWER_QUALITY EVOL_VIEWER_SCENARIO; do
    [[ -n "${!v:-}" ]] && vars="$vars:$v"
done
WSLENV="${WSLENV:+$WSLENV:}$vars" cmd.exe /d /c 'C:\dev\evolution-look\look_bench.bat' "$@" || true
echo "$out"
