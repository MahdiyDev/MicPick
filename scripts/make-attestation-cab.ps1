<#
.SYNOPSIS
  Packs micpickvad.sys/.inf/.pdb into a CAB for Microsoft attestation signing, signed with your
  EV code-signing certificate. Upload the CAB in Partner Center (Hardware > Submit new hardware),
  download the signed result, then build the installer with:
      scripts\build-installer.ps1 -SignedDriverDir <folder with the signed .sys/.inf/.cat>
  The resulting installer's driver loads with Secure Boot on; no test mode or test certificate.

.PARAMETER EvThumbprint  SHA-1 thumbprint of the EV code-signing certificate (on its USB token / store).
#>
[CmdletBinding()]
param([Parameter(Mandatory)] [string]$EvThumbprint)
$ErrorActionPreference = 'Stop'
$repo = Resolve-Path (Join-Path $PSScriptRoot '..')
& (Join-Path $PSScriptRoot 'build-driver.ps1')

$pkg = Join-Path $repo 'windows\driver\build\package'
$stage = Join-Path $repo 'windows\driver\build\attestation'
$dist = Join-Path $repo 'dist'
Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$stage\micpickvad", $dist | Out-Null
# Microsoft re-signs the .sys and generates the catalog; send the binary, INF and symbols.
Copy-Item "$pkg\micpickvad.sys", "$pkg\micpickvad.inf", (Join-Path $repo 'windows\driver\build\micpickvad.pdb') "$stage\micpickvad"

$cab = Join-Path $dist 'micpickvad-attestation.cab'
@"
.OPTION EXPLICIT
.Set CabinetFileCountThreshold=0
.Set FolderFileCountThreshold=0
.Set FolderSizeThreshold=0
.Set MaxCabinetSize=0
.Set MaxDiskFileCount=0
.Set MaxDiskSize=0
.Set CompressionType=MSZIP
.Set Cabinet=on
.Set Compress=on
.Set CabinetNameTemplate=$(Split-Path $cab -Leaf)
.Set DiskDirectoryTemplate=$dist
.Set InfFileName=$stage\setup.inf
.Set RptFileName=$stage\setup.rpt
.Set DestinationDir=micpickvad
"$stage\micpickvad\micpickvad.sys"
"$stage\micpickvad\micpickvad.inf"
"$stage\micpickvad\micpickvad.pdb"
"@ | Set-Content "$stage\cab.ddf" -Encoding ascii
& makecab.exe /F "$stage\cab.ddf" | Out-Null
if ($LASTEXITCODE) { throw 'makecab failed' }

$kits = "${env:ProgramFiles(x86)}\Windows Kits\10"
$signtool = Get-ChildItem "$kits\bin\*\x64\signtool.exe" | Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
& $signtool sign /fd sha256 /sha1 $EvThumbprint /tr http://timestamp.digicert.com /td sha256 $cab
if ($LASTEXITCODE) { throw 'signing the CAB failed (is the EV token plugged in?)' }
Write-Host "Ready for Partner Center: $cab"
