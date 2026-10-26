#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
if ! command -v powershell.exe >/dev/null 2>&1; then
  echo "powershell.exe is unavailable; run this from WSL2 with Windows interop enabled." >&2
  exit 1
fi

script_path="$(wslpath -w "$repo_root/tools/windows/run_viewer.ps1")"
project_path="$(wslpath -w "$repo_root/game")"
exec powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$script_path" -ProjectPath "$project_path" "$@"
