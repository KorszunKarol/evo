[CmdletBinding()]
param(
    [string]$BuildDir = 'build-win',
    [ValidateSet('Debug', 'Release', 'RelWithDebInfo', 'MinSizeRel')]
    [string]$BuildType = 'RelWithDebInfo',
    [ValidateSet('auto', 'Ninja', 'Visual Studio 17 2022', 'NMake Makefiles')]
    [string]$Generator = 'auto'
)

$ErrorActionPreference = 'Stop'
$repoRootRaw = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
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

function Get-VsInstallPath {
    $pf = [Environment]::GetFolderPath('ProgramFilesX86')
    $vswhere = Join-Path $pf 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path $vswhere)) {
        return $null
    }
    $path = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace($path)) {
        return $null
    }
    return $path.Trim()
}

function Get-VsDevCmdPath {
    $installPath = Get-VsInstallPath
    if ([string]::IsNullOrWhiteSpace($installPath)) {
        return $null
    }
    $path = Join-Path $installPath 'Common7\Tools\VsDevCmd.bat'
    if (Test-Path $path) {
        return $path
    }
    return $null
}

function Invoke-Checked {
    param(
        [Parameter(Mandatory = $true)][string[]]$CommandArgs,
        [Parameter(Mandatory = $true)][string]$Description
    )

    & cmake @CommandArgs
    if ($LASTEXITCODE -ne 0) {
        throw "$Description failed with exit code $LASTEXITCODE"
    }
}

function Invoke-VsDevCmdCmakeConfigure {
    param(
        [Parameter(Mandatory = $true)][string]$VsDevCmdPath,
        [Parameter(Mandatory = $true)][string]$RepoRoot,
        [Parameter(Mandatory = $true)][string]$BuildPath,
        [Parameter(Mandatory = $true)][string]$BuildType
    )

    $cmd = ('call "{0}" -arch=x64 && cmake -S "{1}" -B "{2}" -G "NMake Makefiles" -DCMAKE_BUILD_TYPE={3}' -f `
        $VsDevCmdPath, $RepoRoot, $BuildPath, $BuildType)
    cmd.exe /d /c $cmd
    if ($LASTEXITCODE -ne 0) {
        throw "cmake configure (NMake + VsDevCmd) failed with exit code $LASTEXITCODE"
    }
}

function Get-CachedGenerator {
    param([Parameter(Mandatory = $true)][string]$BuildPath)
    $cachePath = Join-Path $BuildPath 'CMakeCache.txt'
    if (-not (Test-Path $cachePath)) {
        return $null
    }
    $line = Get-Content $cachePath | Where-Object { $_ -like 'CMAKE_GENERATOR:*' } | Select-Object -First 1
    if (-not $line) {
        return $null
    }
    return ($line -split '=', 2)[1]
}

function Reset-StaleBuildCache {
    param([Parameter(Mandatory = $true)][string]$BuildPath)
    Remove-Item -Force -ErrorAction SilentlyContinue (Join-Path $BuildPath 'CMakeCache.txt')
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue (Join-Path $BuildPath 'CMakeFiles')
}

$resolvedGenerator = $Generator
if ($Generator -eq 'auto') {
    if (Get-Command ninja -ErrorAction SilentlyContinue) {
        $resolvedGenerator = 'Ninja'
    } elseif (Get-VsInstallPath) {
        # Prefer NMake in auto mode because it reliably inherits SDK/lib paths from VsDevCmd.
        $resolvedGenerator = 'NMake Makefiles'
    } else {
        throw "No supported generator detected. Install Ninja or Visual Studio 2022 C++ tools."
    }
}

Write-Host "== Configure (Windows) =="
Write-Host "Repo: $repoRoot"
Write-Host "BuildDir: $BuildDir"
Write-Host "BuildPath: $buildPath"
Write-Host "BuildType: $BuildType"

if ($repoRoot -like '\\*' -and $resolvedGenerator -eq 'Ninja') {
    Write-Host "UNC source detected; using a local Windows build path to avoid CMD UNC path issues."
}
Write-Host "Generator: $resolvedGenerator"

$cachedGenerator = Get-CachedGenerator -BuildPath $buildPath
if (-not [string]::IsNullOrWhiteSpace($cachedGenerator) -and $cachedGenerator -ne $resolvedGenerator) {
    Write-Host "Detected generator mismatch in existing build dir: '$cachedGenerator' -> '$resolvedGenerator'."
    Write-Host "Resetting stale CMake cache files in: $buildPath"
    Reset-StaleBuildCache -BuildPath $buildPath
}

if ($resolvedGenerator -eq 'Ninja') {
    Invoke-Checked -Description 'cmake configure (Ninja)' -CommandArgs @(
        '-S', $repoRoot,
        '-B', $buildPath,
        '-G', 'Ninja',
        "-DCMAKE_BUILD_TYPE=$BuildType"
    )
} elseif ($resolvedGenerator -eq 'Visual Studio 17 2022') {
    Invoke-Checked -Description 'cmake configure (Visual Studio)' -CommandArgs @(
        '-S', $repoRoot,
        '-B', $buildPath,
        '-G', 'Visual Studio 17 2022',
        '-A', 'x64'
    )
} else {
    $vsDevCmd = Get-VsDevCmdPath
    if ([string]::IsNullOrWhiteSpace($vsDevCmd)) {
        throw "VsDevCmd.bat not found. Install Visual Studio 2022 Build Tools."
    }
    Invoke-VsDevCmdCmakeConfigure -VsDevCmdPath $vsDevCmd -RepoRoot $repoRoot -BuildPath $buildPath -BuildType $BuildType
}
