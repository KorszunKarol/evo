param(
    [string]$StagePath = 'C:\dev\evolution-live-preview',
    [string]$DependencyCache = 'C:\dev\evolution-graphics-preview\build-win\_deps'
)
$ErrorActionPreference = 'Stop'
$vs = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat'
$cmake = 'C:\Program Files\CMake\bin\cmake.exe'
if (-not (Test-Path $vs) -or -not (Test-Path $cmake)) { throw 'Visual Studio Build Tools and CMake are required.' }
$cacheArgument = if (Test-Path $DependencyCache) { "-DFETCHCONTENT_BASE_DIR=`"$DependencyCache`"" } else { '' }
$batch = @"
@echo off
call "$vs" -arch=x64
if errorlevel 1 exit /b %errorlevel%
"$cmake" -S "$StagePath" -B "$StagePath\build-win" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo $cacheArgument > "$StagePath\configure.log" 2>&1
if errorlevel 1 exit /b %errorlevel%
"$cmake" --build "$StagePath\build-win" --target evolution_sim_gdextension --parallel 6 > "$StagePath\build.log" 2>&1
exit /b %errorlevel%
"@
$batch | Set-Content "$StagePath\build_native.cmd" -Encoding ASCII
& cmd.exe /c "$StagePath\build_native.cmd"
if ($LASTEXITCODE -ne 0) { throw "Native build failed; inspect $StagePath\build.log and configure.log" }
Copy-Item "$StagePath\game\addons\evolution_sim\evolution_sim.windows.template_release.x86_64.dll" "$StagePath\game\addons\evolution_sim\evolution_sim.windows.template_debug.x86_64.dll" -Force
