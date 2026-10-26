[CmdletBinding()]
param(
    [string]$Godot = '',
    [int]$Seconds = 30,
    [string]$CaptureDirectory = ''
)

$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$projectPath = Join-Path $repoRoot 'game'
$extension = Join-Path $projectPath 'addons\evolution_sim\evolution_sim.windows.template_release.x86_64.dll'
if (-not (Test-Path $extension)) { throw "Missing release GDExtension: $extension" }
if ([string]::IsNullOrWhiteSpace($Godot)) {
    $Godot = (Get-Command godot -ErrorAction SilentlyContinue).Source
}
if ([string]::IsNullOrWhiteSpace($Godot) -or -not (Test-Path $Godot)) {
    throw 'Godot.exe was not found. Pass -Godot explicitly.'
}
if (Get-Command nvidia-smi -ErrorAction SilentlyContinue) {
    Write-Host '== NVIDIA GPU ==' -ForegroundColor Cyan
    nvidia-smi --query-gpu=name,driver_version --format=csv,noheader
} else {
    Write-Warning 'nvidia-smi is unavailable; GPU evidence cannot be recorded.'
}
$logPath = Join-Path $repoRoot 'viewer_smoke_windows.log'
$env:EVOL_VIEWER_PERF_SECONDS = [string]$Seconds
$env:EVOL_VIEWER_PERF_LOG_INTERVAL = '1'
$captureRoot = if ([string]::IsNullOrWhiteSpace($CaptureDirectory)) { Join-Path $repoRoot 'viewer_captures' } else { (Resolve-Path $CaptureDirectory).Path }
New-Item -ItemType Directory -Force -Path $captureRoot | Out-Null
$env:EVOL_VIEWER_SCREENSHOT = Join-Path $captureRoot 'showcase.png'
$env:EVOL_VIEWER_SCREENSHOTS = '3,10,30'
$metadataPath = Join-Path $captureRoot 'showcase_metadata.json'
$gpuName = if (Get-Command nvidia-smi -ErrorAction SilentlyContinue) { (nvidia-smi --query-gpu=name --format=csv,noheader | Select-Object -First 1).Trim() } else { 'unknown' }
$metadata = [ordered]@{
    scenario = if ($env:EVOL_VIEWER_SCENARIO) { $env:EVOL_VIEWER_SCENARIO } else { 'product_viewer' }
    seed = if ($env:EVOL_VIEWER_SEED) { $env:EVOL_VIEWER_SEED } else { 'scenario-defined' }
    quality = if ($env:EVOL_VIEWER_QUALITY) { $env:EVOL_VIEWER_QUALITY } else { 'default' }
    resolution = 'runtime-defined'
    renderer = 'forward_plus'
    gpu = $gpuName
    capture_seconds = @(3, 10, 30)
}
$metadata | ConvertTo-Json | Set-Content -Encoding UTF8 $metadataPath
Write-Host "Running $Seconds second native viewer smoke test"
& $Godot --path $projectPath --headless 2>&1 | Tee-Object -FilePath $logPath
if ($LASTEXITCODE -ne 0) { throw "Godot smoke test failed with exit code $LASTEXITCODE" }
if (-not (Select-String -Path $logPath -Pattern 'VIEWER_PERF' -Quiet)) {
    Write-Warning 'No VIEWER_PERF line was emitted; verify the project reached Main.gd.'
}
Write-Host "Smoke log: $logPath"
foreach ($index in 1..3) {
    $capture = Join-Path $captureRoot ("showcase.{0:D2}.png" -f $index)
    if (-not (Test-Path $capture)) { throw "Missing showcase capture: $capture" }
}
Write-Host "Showcase captures: $captureRoot"
Write-Host "Showcase metadata: $metadataPath"
