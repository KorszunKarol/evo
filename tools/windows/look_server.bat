@echo off
setlocal
set GODOT=C:\tools\godot\Godot_v4.4.1-stable_win64_console.exe
set PROJECT=C:\dev\evolution-look\game
if /I "%1"=="import" (
    "%GODOT%" --headless --path "%PROJECT%" --editor --import
    exit /b
)
if "%EVOL_LOOK_SERVER_DIR%"=="" exit /b 2
if "%EVOL_LOOK_WORLD%"=="" exit /b 2
if not exist "%EVOL_LOOK_SERVER_DIR%" mkdir "%EVOL_LOOK_SERVER_DIR%"
"%GODOT%" --path "%PROJECT%" --rendering-method forward_plus --rendering-driver vulkan --resolution 1280x720 --disable-vsync --log-file "%EVOL_LOOK_SERVER_DIR%\engine.log" res://tools/lookdev/LookServer.tscn
exit /b %errorlevel%
