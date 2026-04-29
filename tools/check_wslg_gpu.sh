#!/usr/bin/env bash
set -euo pipefail

echo "== WSL =="
uname -a
echo

echo "== WSLg environment =="
env | grep -E '^(DISPLAY|WAYLAND_DISPLAY|XDG_RUNTIME_DIR|PULSE_SERVER|LIBGL_ALWAYS_SOFTWARE|VK_ICD_FILENAMES|MESA_D3D12_DEFAULT_ADAPTER_NAME)=' || true
display_for_probe="${DISPLAY:-:0}"
if [[ -S /mnt/wslg/runtime-dir/wayland-0 && "${DISPLAY:-}" != ":0" ]]; then
    echo "warning: WSLg socket exists, but DISPLAY is '${DISPLAY:-unset}'. Probing with DISPLAY=:0."
    display_for_probe=":0"
fi
if [[ -n "${LIBGL_ALWAYS_SOFTWARE:-}" ]]; then
    echo "warning: LIBGL_ALWAYS_SOFTWARE is set; this disables hardware OpenGL acceleration."
fi
echo

echo "== WSLg sockets =="
ls -l /mnt/wslg/runtime-dir /tmp/.X11-unix /mnt/wslg/.X11-unix 2>/dev/null || true
echo

echo "== GPU devices =="
ls -l /dev/dxg 2>/dev/null || echo "/dev/dxg missing"
echo

echo "== NVIDIA =="
if command -v nvidia-smi >/dev/null 2>&1; then
    nvidia-smi || true
else
    echo "nvidia-smi missing"
fi
echo

echo "== OpenGL renderer =="
if command -v glxinfo >/dev/null 2>&1; then
    env -u LIBGL_ALWAYS_SOFTWARE \
        DISPLAY="${display_for_probe}" \
        XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/mnt/wslg/runtime-dir}" \
        WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-wayland-0}" \
        MESA_D3D12_DEFAULT_ADAPTER_NAME="${MESA_D3D12_DEFAULT_ADAPTER_NAME:-NVIDIA}" \
        glxinfo -B || true
else
    echo "glxinfo missing"
fi
echo

echo "== Vulkan summary =="
if command -v vulkaninfo >/dev/null 2>&1; then
    env -u LIBGL_ALWAYS_SOFTWARE \
        DISPLAY="${display_for_probe}" \
        XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/mnt/wslg/runtime-dir}" \
        WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-wayland-0}" \
        vulkaninfo --summary || true
else
    echo "vulkaninfo missing"
fi
