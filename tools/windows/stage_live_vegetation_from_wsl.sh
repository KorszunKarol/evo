#!/usr/bin/env bash
# Stage the current simulation core and graphics frontend without modifying either
# lane's pre-existing work. Native binaries and imports stay in the local C: stage.
set -euo pipefail
sim_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
graphics_root="${EVOL_GRAPHICS_SOURCE:-/home/karolito/evolution-graphics}"
integration_root="${EVOL_INTEGRATION_SOURCE:-/home/karolito/evolution-integration}"
stage="${EVOL_NATIVE_STAGE:-/mnt/c/dev/evolution-live-preview}"
if [[ ! -d "$integration_root/.git" && ! -f "$integration_root/.git" ]]; then
    echo 'Create the dev integration worktree before staging.' >&2
    exit 1
fi
for directory in sim tests proto cmake; do
    if [[ -d "$sim_root/$directory" ]]; then
        rsync -a "$sim_root/$directory/" "$integration_root/$directory/"
    fi
done
cp "$sim_root/CMakeLists.txt" "$sim_root/CMakePresets.json" "$integration_root/"
rsync -a --exclude='.godot' --exclude='*.so' --exclude='*.dll' "$graphics_root/game/" "$integration_root/game/"
# Shared render contracts are authored in the simulation lane; the native
# consumer's matching implementation is staged from the graphics lane.
mkdir -p "$integration_root/tools/ecology"
cp "$sim_root/tools/ecology/plant_community_probe.cpp" "$integration_root/tools/ecology/"
mkdir -p "$stage"
for directory in sim tests proto cmake tools/ecology game; do
    if [[ -d "$integration_root/$directory" ]]; then
        mkdir -p "$stage/$directory"
        rsync -a --exclude='.godot' --exclude='*.so' --exclude='*.dll' "$integration_root/$directory/" "$stage/$directory/"
    fi
done
cp "$integration_root/CMakeLists.txt" "$stage/"
python3 - "$sim_root" "$graphics_root" "$stage" <<'PY'
import hashlib,json,subprocess,sys
from pathlib import Path
sim,graphics,stage=map(Path,sys.argv[1:])
def provenance(root, directories):
    files={}
    for folder in directories:
        for p in sorted((root/folder).rglob('*')):
            if p.is_file() and '.godot' not in p.parts and p.suffix not in ['.so','.dll']:
                files[str(p.relative_to(root))]=hashlib.sha256(p.read_bytes()).hexdigest()
    return {'commit':subprocess.check_output(['git','-C',str(root),'rev-parse','HEAD'],text=True).strip(),
            'dirty':subprocess.check_output(['git','-C',str(root),'status','--short'],text=True), 'sha256':files}
(stage/'source_provenance.json').write_text(json.dumps({'sim':provenance(sim,['sim']), 'graphics':provenance(graphics,['game/scripts','game/native'])},indent=2)+'\n')
PY
printf 'Integrated sources staged at %s\n' "$stage"
