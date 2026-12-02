<#
.SYNOPSIS
  Prepares this PC to load the test-signed MicPick driver. Run as Administrator.

  Step A (Secure Boot still ON):  suspends BitLocker for 2 reboots so changing the firmware
          setting does not trigger a BitLocker recovery-key prompt, then tells you to disable
          Secure Boot in the UEFI/BIOS setup.
  Step B (Secure Boot OFF):       enables test signing (bcdedit) and asks you to reboot.

  Undo later:  bcdedit /set testsigning off ; re-enable Secure Boot in firmware.
#>
#Requires -RunAsAdministrator
$ErrorActionPreference = 'Stop'

$secureBoot = $false
try { $secureBoot = Confirm-SecureBootUEFI } catch { $secureBoot = $false }
$testSigning = (bcdedit /enum '{current}') -match 'testsigning\s+Yes'

if ($testSigning) {
    Write-Host 'Test signing is already ON.' -ForegroundColor Green
    Write-Host 'If you have rebooted since enabling it, run: scripts\install-driver.ps1'
    return
}

if ($secureBoot) {
    Write-Host 'Secure Boot is ON. Test-signed drivers cannot load while it is on.' -ForegroundColor Yellow
    $bl = Get-BitLockerVolume -MountPoint $env:SystemDrive -ErrorAction SilentlyContinue
    if ($bl -and $bl.ProtectionStatus -eq 'On') {
        Write-Host "Suspending BitLocker on $env:SystemDrive for the next 2 restarts (it resumes automatically)..."
        Suspend-BitLocker -MountPoint $env:SystemDrive -RebootCount 2 | Out-Null
        Write-Host 'BitLocker suspended.' -ForegroundColor Green
    }
    Write-Host ''
    Write-Host 'Next:' -ForegroundColor Cyan
    Write-Host '  1. Restart and open UEFI/BIOS setup (or: Settings > System > Recovery > Advanced startup >'
    Write-Host '     Troubleshoot > Advanced options > UEFI Firmware Settings).'
    Write-Host '  2. Disable "Secure Boot" (usually under Boot or Security), save and exit.'
    Write-Host '  3. Back in Windows, run this script again (as Administrator).'
    return
}

Write-Host 'Secure Boot is OFF. Enabling test signing...'
bcdedit /set testsigning on
if ($LASTEXITCODE) { throw 'bcdedit failed' }
Write-Host 'Test signing enabled. Restart Windows, then run scripts\install-driver.ps1 as Administrator.' -ForegroundColor Green
