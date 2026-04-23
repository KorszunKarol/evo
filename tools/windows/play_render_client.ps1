[CmdletBinding()]
param(
    [string]$BuildDir = 'build-win',
    [ValidateSet('Debug', 'Release', 'RelWithDebInfo', 'MinSizeRel')]
    [string]$BuildType = 'RelWithDebInfo',
    [switch]$Clean,
    [switch]$SkipConfigure,
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'

$repoRootRaw = (Resolve-Path (Join-Path $PSScriptRoot '..\\..')).Path
$repoRoot = [System.IO.Path]::GetFullPath(($repoRootRaw -replace '^[^:]+::', ''))

function Resolve-BuildPath {
    param(
        [Parameter(Mandatory = $true)][string]$RepoRoot,
        [Parameter(Mandatory = $true)][string]$BuildDir
    )
    if ([System.IO.Path]::IsPathRooted($BuildDir)) {
        return $BuildDir
    }
    if ($RepoRoot -like '\\*') {
        return (Join-Path (Join-Path $env:LOCALAPPDATA 'evolution-build') $BuildDir)
    }
    return (Join-Path $RepoRoot $BuildDir)
}

$buildPath = Resolve-BuildPath -RepoRoot $repoRoot -BuildDir $BuildDir
$configureScript = Join-Path $PSScriptRoot 'configure.ps1'
$buildScript = Join-Path $PSScriptRoot 'build.ps1'
$runScript = Join-Path $PSScriptRoot 'run_render_client.ps1'

Write-Host "== Play Render Client =="
Write-Host "Repo: $repoRoot"
Write-Host "BuildPath: $buildPath"
Write-Host "BuildType: $BuildType"

if ($Clean) {
    Write-Host "Cleaning build directory: $buildPath"
    Remove-Item -Recurse -Force $buildPath -ErrorAction SilentlyContinue
}

if (-not $SkipConfigure) {
    & $configureScript -BuildDir $BuildDir -BuildType $BuildType
}

if (-not $SkipBuild) {
    & $buildScript -BuildDir $BuildDir -Configuration $BuildType -Targets 'render_client'
}

& $runScript -BuildDir $BuildDir -Configuration $BuildType
