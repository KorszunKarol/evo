#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
godot_bin="${repo_root}/tools/godot/Godot_v4.2.2-stable_linux.x86_64"

if [[ ! -x "${godot_bin}" ]]; then
    echo "Godot 4.2.2 is missing at ${godot_bin}" >&2
    echo "Download it from https://github.com/godotengine/godot/releases/tag/4.2.2-stable" >&2
    exit 1
fi

if [[ -S /mnt/wslg/runtime-dir/wayland-0 ]]; then
    export XDG_RUNTIME_DIR="/mnt/wslg/runtime-dir"
    export WAYLAND_DISPLAY="wayland-0"
    export DISPLAY=":0"
    export PULSE_SERVER="unix:/mnt/wslg/PulseServer"
else
    export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/mnt/wslg/runtime-dir}"
    export WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-wayland-0}"
    export DISPLAY="${DISPLAY:-:0}"
    export PULSE_SERVER="${PULSE_SERVER:-unix:/mnt/wslg/PulseServer}"
fi
export XDG_DATA_HOME="${repo_root}/.local/share"
export XDG_CONFIG_HOME="${repo_root}/.local/config"
export XDG_CACHE_HOME="${repo_root}/.local/cache"

mkdir -p "${XDG_DATA_HOME}" "${XDG_CONFIG_HOME}" "${XDG_CACHE_HOME}"

# Some shells on this machine force software OpenGL globally. Clearing this keeps
# WSLg's accelerated D3D12 OpenGL path available.
unset LIBGL_ALWAYS_SOFTWARE

# On hybrid laptops WSLg/Mesa often defaults to the integrated GPU. Ask the D3D12
# backend for the discrete NVIDIA adapter when present; Mesa falls back safely if
# no adapter name matches. Set EVOL_WSL_GPU_ADAPTER=AMD/Intel/etc. to override.
export MESA_D3D12_DEFAULT_ADAPTER_NAME="${MESA_D3D12_DEFAULT_ADAPTER_NAME:-${EVOL_WSL_GPU_ADAPTER:-NVIDIA}}"

godot_args=("--path" "${repo_root}/game")
case " $* " in
    *" --headless "*|*" --display-driver "*|*" --rendering-driver "*|*" --rendering-method "*)
        ;;
    *)
        # This WSL2 setup exposes accelerated OpenGL through WSLg/D3D12, while
        # Vulkan currently reports only llvmpipe. Use Godot's compatibility
        # renderer by default for an actual GPU-backed product window.
        godot_args+=("--display-driver" "x11")
        godot_args+=("--rendering-driver" "opengl3")
        godot_args+=("--rendering-method" "gl_compatibility")
        ;;
esac

exec "${godot_bin}" "${godot_args[@]}" "$@"
