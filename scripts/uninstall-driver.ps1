<#
.SYNOPSIS
  Removes the MicPick virtual microphone device and driver package. Run as Administrator.
  Works in Safe Mode too (recovery).
#>
#Requires -RunAsAdministrator
$ErrorActionPreference = 'Continue'
$kits = "${env:ProgramFiles(x86)}\Windows Kits\10"
$devcon = Get-ChildItem "$kits\Tools\*\x64\devcon.exe" -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty FullName
if ($devcon) { & $devcon remove 'ROOT\MicPickVAD' }
else {
    Get-PnpDevice | Where-Object { $_.HardwareID -contains 'ROOT\MicPickVAD' } |
        ForEach-Object { pnputil /remove-device $_.InstanceId }
}
# Delete the driver package(s) from the driver store.
$pkgs = pnputil /enum-drivers | Out-String
foreach ($m in [regex]::Matches($pkgs, '(oem\d+\.inf)\s*\r?\n\s*Original Name:\s*micpickvad\.inf')) {
    pnputil /delete-driver $m.Groups[1].Value /uninstall /force
}
Write-Host 'MicPick driver removed. (Test signing stays on: bcdedit /set testsigning off to disable.)'
