@echo off
rem Windows Forward+ lane for the LookBench capture rig. Run through
rem tools/windows/look_bench_from_wsl.sh, which stages game/ and forwards the
rem EVOL_CAPTURE_* environment via WSLENV.
rem   look_bench.bat import          re-import the staged project (after new assets/classes)
rem   look_bench.bat [extra godot args]   render the capture matrix into %EVOL_CAPTURE_DIR%
setlocal
set GODOT=C:\tools\godot\Godot_v4.4.1-stable_win64_console.exe
set PROJECT=C:\dev\evolution-look\game
if /I "%1"=="import" (
    "%GODOT%" --headless --path "%PROJECT%" --editor --import > C:\dev\evolution-look\import.log 2>&1
    exit /b %errorlevel%
)
if "%EVOL_CAPTURE_DIR%"=="" (
    echo EVOL_CAPTURE_DIR is required
    exit /b 2
)
if not exist "%EVOL_CAPTURE_DIR%" mkdir "%EVOL_CAPTURE_DIR%"
if "%EVOL_CAPTURE_RES%"=="" set EVOL_CAPTURE_RES=1280x720
"%GODOT%" --path "%PROJECT%" --rendering-method forward_plus --rendering-driver vulkan --resolution %EVOL_CAPTURE_RES% --fixed-fps 30 --disable-vsync %* res://tools/CaptureRig.tscn > "%EVOL_CAPTURE_DIR%\log.txt" 2>&1
exit /b %errorlevel%
