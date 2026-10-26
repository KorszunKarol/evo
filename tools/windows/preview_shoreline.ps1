param(
    [string]$ProjectPath = 'C:\dev\evolution-graphics-preview\game',
    [string]$CapturePath = 'C:\dev\evolution-art-cache\shoreline-preview.png'
)
$ErrorActionPreference = 'Stop'
$godot = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\GodotEngine.GodotEngine_*" -Filter 'Godot*_console.exe' -Recurse | Select-Object -First 1
if (-not $godot) { throw 'Windows Godot is not installed in the WinGet package directory.' }
if (-not (Test-Path "$ProjectPath\project.godot")) { throw "Missing Godot project: $ProjectPath" }
$logDirectory = Split-Path $CapturePath -Parent
New-Item -ItemType Directory -Force -Path $logDirectory | Out-Null
$importProcess = Start-Process -FilePath $godot.FullName -ArgumentList @('--headless', '--path', "`"$ProjectPath`"", '--rendering-method', 'forward_plus', '--editor', '--import') -Wait -PassThru -RedirectStandardOutput "$logDirectory\shoreline-import.log" -RedirectStandardError "$logDirectory\shoreline-import-errors.log"
if ($importProcess.ExitCode -ne 0) { throw "Godot import failed; see $logDirectory\shoreline-import.log" }
$importErrors = Get-Content "$logDirectory\shoreline-import-errors.log" -Raw
if ($importErrors -match '(SCRIPT ERROR|SHADER ERROR|^ERROR:)') { throw "Godot import reported errors; see $logDirectory\shoreline-import-errors.log" }
$env:EVOL_SHORELINE_CAPTURE = $CapturePath
Start-Process -FilePath $godot.FullName -ArgumentList @('--path', "`"$ProjectPath`"", '--rendering-method', 'forward_plus', '--rendering-driver', 'vulkan', '--resolution', '1600x900', 'res://scenes/ShorelineStudy.tscn') -RedirectStandardOutput "$logDirectory\shoreline-run.log" -RedirectStandardError "$logDirectory\shoreline-errors.log" -PassThru | Select-Object Id
