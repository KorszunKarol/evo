# Windows Native Runtime Workflow

This project uses a Windows-first runtime path for the Godot product frontend and deterministic simulation validation.
WSL remains the preferred environment for coding agents and Linux tooling.

## Canonical Layout

- Repository location: `C:\dev\evolution`
- WSL access path: `/mnt/c/dev/evolution`
- Windows build directory: `build-win`
- WSL/Linux build directory: `build`

## One-Time Setup (Windows 11)

1. Install Visual Studio 2022 with C++ desktop tools.
2. Install CMake. Install Ninja for the preferred fast path.
3. Install current NVIDIA graphics driver.
4. Open **Developer PowerShell for VS 2022** in `C:\dev\evolution`.

## Bootstrap + Configure

```powershell
.\tools\windows\bootstrap.ps1
.\tools\windows\configure.ps1 -BuildDir build-win -BuildType RelWithDebInfo
```

`configure.ps1` auto-selects generator:

- `Ninja` when available
- fallback: `NMake Makefiles` via `VsDevCmd` when Ninja is unavailable
- optional explicit mode: `Visual Studio 17 2022`

## Build + Test

```powershell
.\tools\windows\build.ps1 -BuildDir build-win
.\tools\windows\test.ps1 -BuildDir build-win
```

## Run Godot Product Frontend

```powershell
.\tools\windows\build.ps1 -BuildDir build-win -Targets evolution_sim_gdextension
godot4 --path game
```

## WSL Usage (Secondary)

- Use WSL for repository tooling, scripts, and analysis.
- Prefer running GUI/rendering natively on Windows for stable input and GPU performance.

## Local Validation Policy (No CI/CD)

Before merging to `master`, run local gates:

1. WSL gate: build + test (`build/`)
2. Windows gate: configure + build + test (`build-win/`)
3. Runtime gate: launch Godot with `--path game`, verify the extension loads, then reset/tick/fetch a snapshot.
