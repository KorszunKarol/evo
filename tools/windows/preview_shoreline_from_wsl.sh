#!/usr/bin/env bash
set -euo pipefail
repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
stage='/mnt/c/dev/evolution-graphics-preview'
if [[ ! -f "$stage/game/addons/evolution_sim/evolution_sim.windows.template_release.x86_64.dll" ]]; then
    echo 'The isolated Windows preview extension must be built first.' >&2
    exit 1
fi
rsync -a --exclude='.godot' --exclude='*.so' --exclude='*.import' "$repo_root/game/" "$stage/game/"
# Keep reviewed forest import settings; retain native imports for older assets.
rsync -a --include='*/' --include='*.import' --exclude='*' "$repo_root/game/assets/forest/" "$stage/game/assets/forest/"
# The editor/debug engine can load the release extension ABI. Preserve the
# separate release build while supplying the descriptor's debug filename.
if [[ ! -f "$stage/game/addons/evolution_sim/evolution_sim.windows.template_debug.x86_64.dll" ]]; then
    cp "$stage/game/addons/evolution_sim/evolution_sim.windows.template_release.x86_64.dll" "$stage/game/addons/evolution_sim/evolution_sim.windows.template_debug.x86_64.dll"
fi
cp "$repo_root/tools/windows/preview_shoreline.ps1" "$stage/preview_shoreline.ps1"
/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe -NoProfile -ExecutionPolicy Bypass -File 'C:\dev\evolution-graphics-preview\preview_shoreline.ps1'
