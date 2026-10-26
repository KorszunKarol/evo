param(
    [string]$ProjectPath = 'C:\dev\evolution-live-preview\game',
    [string]$CapturePath = 'C:\dev\evolution-live-preview\captures\live-shoreline.png',
    [double]$PerfSeconds = 0,
    [double]$CaptureSimSeconds = 22
)
$ErrorActionPreference = 'Stop'
$godot = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\GodotEngine.GodotEngine_*" -Filter 'Godot*_console.exe' -Recurse | Select-Object -First 1
if (-not $godot) { throw 'Windows Godot is missing.' }
$logDirectory = Split-Path $CapturePath -Parent
New-Item -ItemType Directory -Force -Path $logDirectory | Out-Null
$importProcess = Start-Process -FilePath $godot.FullName -ArgumentList @('--headless', '--path', "`"$ProjectPath`"", '--rendering-method', 'forward_plus', '--editor', '--import') -Wait -PassThru -RedirectStandardOutput "$logDirectory\live-import.log" -RedirectStandardError "$logDirectory\live-import-errors.log"
$importErrors = Get-Content "$logDirectory\live-import-errors.log" -Raw
if ($importProcess.ExitCode -ne 0 -or $importErrors -match '(SCRIPT ERROR|SHADER ERROR|^ERROR:)') { throw "Import failed; inspect $logDirectory\live-import-errors.log" }
# Replace only project viewers from this task, leaving unrelated applications alone.
Get-CimInstance Win32_Process | Where-Object { $_.Name -like 'Godot*' -and $_.CommandLine -match 'evolution-(graphics|live)-preview' -and $_.CommandLine -notmatch '--editor' } | ForEach-Object { Stop-Process -Id $_.ProcessId -ErrorAction SilentlyContinue }
$env:EVOL_SHORELINE_CAPTURE = $CapturePath
$env:EVOL_VIEWER_PERF_SECONDS = [string]$PerfSeconds
$env:EVOL_SHORELINE_CAPTURE_SIM_SECONDS = [string]$CaptureSimSeconds
Start-Process -FilePath $godot.FullName -ArgumentList @('--path', "`"$ProjectPath`"", '--rendering-method', 'forward_plus', '--rendering-driver', 'vulkan', '--resolution', '1600x900', 'res://scenes/LiveShoreline.tscn') -RedirectStandardOutput "$logDirectory\live-run.log" -RedirectStandardError "$logDirectory\live-errors.log" -PassThru | Select-Object Id
