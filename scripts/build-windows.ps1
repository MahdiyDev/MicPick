<#
.SYNOPSIS
  Configures, builds and tests the MicPick Windows components (user mode) with MSVC + CMake + Ninja.
.EXAMPLE
  .\scripts\build-windows.ps1                 # Release build + tests
  .\scripts\build-windows.ps1 -Config Debug
#>
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release', 'RelWithDebInfo')] [string]$Config = 'Release',
    [switch]$NoTests
)
$ErrorActionPreference = 'Stop'
$repo = Resolve-Path (Join-Path $PSScriptRoot '..')
$src = Join-Path $repo 'windows'
$build = Join-Path $repo "windows\build\$Config"

# Locate Visual Studio (any edition incl. Build Tools) with the x64 C++ toolset.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) { throw 'Visual Studio / Build Tools not found (vswhere.exe missing).' }
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) {
    # An install awaiting a reboot is reported as incomplete; accept it if the toolset is on disk.
    $vs = & $vswhere -all -products * -property installationPath |
        Where-Object { Test-Path (Join-Path $_ 'VC\Tools\MSVC') } | Select-Object -First 1
}
if (-not $vs) { throw 'No Visual Studio installation with the C++ x64 toolset found.' }

# Import the developer environment into this PowerShell session.
$env:Path = "$(Split-Path $vswhere);$env:Path"
Import-Module (Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null

# Prefer standalone CMake/Ninja if installed; VS also ships both.
foreach ($p in "$env:ProgramFiles\CMake\bin", "$env:LOCALAPPDATA\Microsoft\WinGet\Links") {
    if (Test-Path $p) { $env:Path = "$p;$env:Path" }
}

cmake -S $src -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$Config"
if ($LASTEXITCODE) { throw 'CMake configure failed' }
cmake --build $build
if ($LASTEXITCODE) { throw 'Build failed' }

if (-not $NoTests) {
    ctest --test-dir $build --output-on-failure
    if ($LASTEXITCODE) { throw 'Tests failed' }
}
Write-Host "Built: $build\micpick-receiver.exe"
