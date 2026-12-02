<#
.SYNOPSIS
  Installs (or updates) the MicPick virtual microphone driver. Run as Administrator.
  Requires test signing ON (scripts\enable-testsigning.ps1) and a built package
  (scripts\build-driver.ps1).

  Recovery: if Windows fails to boot after installing, start in Safe Mode (the driver is not
  loaded there) and run scripts\uninstall-driver.ps1.
#>
#Requires -RunAsAdministrator
$ErrorActionPreference = 'Stop'
$repo = Resolve-Path (Join-Path $PSScriptRoot '..')
$pkg = Join-Path $repo 'windows\driver\build\package'
$inf = Join-Path $pkg 'micpickvad.inf'
$kits = "${env:ProgramFiles(x86)}\Windows Kits\10"
$devcon = Get-ChildItem "$kits\Tools\*\x64\devcon.exe" | Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName

if (-not (Test-Path $inf)) { throw "Driver package not found: run scripts\build-driver.ps1 first ($pkg)" }
if (-not $devcon) { throw 'devcon.exe not found (install the Windows Driver Kit)' }
if (-not ((bcdedit /enum '{current}') -match 'testsigning\s+Yes')) {
    throw 'Test signing is OFF. Run scripts\enable-testsigning.ps1 (and reboot) first.'
}

# Trust the test certificate so installation does not show an "unknown publisher" prompt.
$cer = Join-Path $pkg 'micpick-test.cer'
foreach ($store in 'Root', 'TrustedPublisher') {
    Import-Certificate -FilePath $cer -CertStoreLocation "Cert:\LocalMachine\$store" | Out-Null
}
Write-Host 'Test certificate trusted.'

$existing = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains 'ROOT\MicPickVAD' }
if ($existing) {
    Write-Host 'Updating existing MicPick device...'
    & $devcon update $inf 'ROOT\MicPickVAD'
} else {
    Write-Host 'Creating MicPick virtual audio device...'
    & $devcon install $inf 'ROOT\MicPickVAD'
}
if ($LASTEXITCODE -gt 1) { throw "devcon failed ($LASTEXITCODE)" }  # 1 = reboot required

Start-Sleep 3
$dev = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains 'ROOT\MicPickVAD' }
$dev | Select-Object Status, Class, FriendlyName, InstanceId | Format-Table -AutoSize | Out-Host
$ep = Get-PnpDevice -Class AudioEndpoint -ErrorAction SilentlyContinue | Where-Object FriendlyName -match 'MicPick'
if ($ep) {
    Write-Host "Endpoint: $($ep.FriendlyName) [$($ep.Status)]" -ForegroundColor Green
    Write-Host 'It should now appear in Settings > System > Sound > Input.'
} else {
    Write-Host 'Device installed, but no MicPick audio endpoint is visible yet. Check Device Manager and' -ForegroundColor Yellow
    Write-Host 'C:\Windows\INF\setupapi.dev.log; a reboot may be required.' -ForegroundColor Yellow
}
