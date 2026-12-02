<#
.SYNOPSIS
  Builds the release Windows app, the driver package and the MSI: dist\MicPick-<version>.msi
.PARAMETER SignedDriverDir
  Folder with the Microsoft attestation-signed driver (micpickvad.sys/.inf/.cat) from Partner Center.
  Without it the MSI ships the test-signed driver (Secure Boot must be off, test mode on).
#>
[CmdletBinding()]
param(
    [string]$Version = '0.3.0',
    [string]$SignedDriverDir
)
$ErrorActionPreference = 'Stop'
$repo = Resolve-Path (Join-Path $PSScriptRoot '..')

& (Join-Path $PSScriptRoot 'build-windows.ps1') -Config Release
if (-not $SignedDriverDir) { & (Join-Path $PSScriptRoot 'build-driver.ps1') }

$env:Path = "$env:ProgramFiles\dotnet;$env:USERPROFILE\.dotnet\tools;$env:Path"
if (-not (Get-Command wix -ErrorAction SilentlyContinue)) {
    throw 'WiX not found: dotnet tool install --global wix --version 5.0.2; wix extension add -g WixToolset.Util.wixext/5.0.2 WixToolset.UI.wixext/5.0.2'
}
$driverDir = if ($SignedDriverDir) { (Resolve-Path $SignedDriverDir).Path } else { Join-Path $repo 'windows\driver\build\package' }
$out = Join-Path $repo "dist\MicPick-$Version.msi"
New-Item -ItemType Directory -Force (Split-Path $out) | Out-Null
$defs = @('-d', "Version=$Version", '-d', "BinDir=$repo\windows\build\Release", '-d', "DriverDir=$driverDir")
if ($SignedDriverDir) { $defs += '-d', 'SignedDriver=1' }
wix build -arch x64 -ext WixToolset.Util.wixext -ext WixToolset.UI.wixext @defs -o $out (Join-Path $repo 'windows\installer\MicPick.wxs')
if ($LASTEXITCODE) { throw 'wix build failed' }
Remove-Item ([IO.Path]::ChangeExtension($out, '.wixpdb')) -ErrorAction SilentlyContinue
Get-Item $out | Select-Object FullName, Length
