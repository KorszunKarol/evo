[CmdletBinding()]
param(
    [string]$Godot = '',
    [string]$ProjectPath = '',
    [ValidateSet('high', 'low')][string]$Quality = 'high',
    [switch]$Editor
)

$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if ([string]::IsNullOrWhiteSpace($ProjectPath)) { $ProjectPath = Join-Path $repoRoot 'game' }
if ([string]::IsNullOrWhiteSpace($Godot)) {
    $candidates = @(
        (Join-Path $env:LOCALAPPDATA 'Programs\Godot\Godot.exe'),
        (Join-Path $env:ProgramFiles 'Godot\Godot.exe'),
        (Join-Path ${env:ProgramFiles(x86)} 'Godot\Godot.exe')
    )
    $Godot = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
}
if ([string]::IsNullOrWhiteSpace($Godot) -or -not (Test-Path $Godot)) {
    throw 'Godot.exe was not found. Pass -Godot C:\path\to\Godot.exe.'
}
if (-not (Test-Path (Join-Path $ProjectPath 'project.godot'))) {
    throw "Godot project not found at $ProjectPath"
}
$env:EVOL_VIEWER_QUALITY = $Quality
$arguments = @('--path', $ProjectPath)
if ($Editor) { $arguments += '--editor' }
Write-Host "Launching native Windows Godot: $Godot"
Write-Host "Project: $ProjectPath"
Write-Host "Quality: $Quality"
& $Godot @arguments
exit $LASTEXITCODE
