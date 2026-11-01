#!/usr/bin/env bash
# Capture standard review shots (wide, medium, close) and an MP4 clip of the
# product viewer. Usage: tools/capture.sh OUT_DIR [warmup_sim_s] [clip_s]
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
out="${1:?usage: tools/capture.sh OUT_DIR [warmup_sim_s] [clip_s]}"
warmup="${2:-20}"
clip="${3:-6}"
godot="${GODOT_BIN:-$root/tools/godot/Godot_v4.4.1-stable_linux.x86_64}"
[[ -x "$godot" ]] || godot="/home/karolito/evolution-sim/tools/godot/Godot_v4.4.1-stable_linux.x86_64"
mkdir -p "$out"
out="$(cd "$out" && pwd)"
unset LIBGL_ALWAYS_SOFTWARE
export MESA_D3D12_DEFAULT_ADAPTER_NAME="${MESA_D3D12_DEFAULT_ADAPTER_NAME:-NVIDIA}"
EVOL_CAPTURE_DIR="$out" EVOL_CAPTURE_WARMUP="$warmup" EVOL_CAPTURE_CLIP="$clip" \
    "$godot" --path "$root/game" --display-driver x11 --rendering-driver opengl3 \
    --rendering-method gl_compatibility --resolution 1280x720 \
    --fixed-fps 30 --disable-vsync res://tools/CaptureRig.tscn 2>&1 | grep -E 'CAPTURE|ERROR|SCRIPT ERROR' || true
if [[ -d "$out/clip" ]] && ls "$out/clip"/*.png >/dev/null 2>&1; then
    ffmpeg -loglevel error -y -framerate 30 -i "$out/clip/%04d.png" -c:v libx264 -pix_fmt yuv420p -crf 20 "$out/clip.mp4"
    rm -rf "$out/clip"
fi
ls "$out"
