#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
duration="${EVOL_VIEWER_PERF_SECONDS:-12}"
log_dir="${repo_root}/output/viewer_perf"
log_file="${log_dir}/godot_wsl_perf_$(date +%Y%m%d_%H%M%S)_$$.log"
gdextension_flavor="${EVOL_VIEWER_GDEXTENSION_FLAVOR:-debug}"
debug_so="${repo_root}/game/addons/evolution_sim/libevolution_sim.linux.template_debug.x86_64.so"
release_so="${repo_root}/game/addons/evolution_sim/libevolution_sim.linux.template_release.x86_64.so"
backup_so="${debug_so}.perf-backup"

restore_debug_so() {
    if [[ -f "${backup_so}" ]]; then
        mv -f "${backup_so}" "${debug_so}"
    fi
}

mkdir -p "${log_dir}"

echo "== Godot WSL viewer perf =="
echo "duration=${duration}s"
echo "gdextension_flavor=${gdextension_flavor}"
echo "log=${log_file}"

case "${gdextension_flavor}" in
    debug)
        ;;
    release)
        if [[ ! -f "${release_so}" ]]; then
            echo "Release GDExtension is missing at ${release_so}" >&2
            echo "Build it with: cmake --build build/linux-release --target evolution_sim_gdextension -j 4" >&2
            exit 1
        fi
        if [[ -f "${backup_so}" ]]; then
            echo "Refusing to overwrite existing backup ${backup_so}" >&2
            exit 1
        fi
        cp -a "${debug_so}" "${backup_so}"
        trap restore_debug_so EXIT
        cp -a "${release_so}" "${debug_so}"
        ;;
    *)
        echo "Unknown EVOL_VIEWER_GDEXTENSION_FLAVOR=${gdextension_flavor}; use debug or release" >&2
        exit 1
        ;;
esac

EVOL_VIEWER_PERF_SECONDS="${duration}" \
EVOL_VIEWER_PERF_LOG_INTERVAL="${EVOL_VIEWER_PERF_LOG_INTERVAL:-1}" \
"${repo_root}/tools/run_godot_wsl.sh" --verbose 2>&1 | tee "${log_file}"

echo
echo "== Summary =="
grep 'OpenGL API' "${log_file}" | tail -1 || true
grep '\[VIEWER_PERF\]' "${log_file}" || true
grep '\[PERF\]' "${log_file}" | tail -3 || true
