<#
.SYNOPSIS
  Builds, catalogs and test-signs the MicPick virtual microphone driver (micpickvad.sys).
  Output: windows\driver\build\package\{micpickvad.sys, micpickvad.inf, micpickvad.cat, micpick-test.cer}

  Uses MSVC + WDK headers/libs directly (no WDK Visual Studio integration required).
  Signing uses a self-signed "MicPick Test" code-signing certificate in CurrentUser\My
  (created on first run). Test-signed drivers load ONLY with test signing enabled.
#>
[CmdletBinding()]
param([switch]$DebugBuild)
$ErrorActionPreference = 'Stop'
$repo = Resolve-Path (Join-Path $PSScriptRoot '..')
$src = Join-Path $repo 'windows\driver'
$out = Join-Path $src 'build'
$pkg = Join-Path $out 'package'
New-Item -ItemType Directory -Force $out, $pkg | Out-Null

# ---- toolchain ---------------------------------------------------------------------------
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -all -products * -property installationPath | Where-Object { Test-Path (Join-Path $_ 'VC\Tools\MSVC') } | Select-Object -First 1
if (-not $vs) { throw 'MSVC not found' }
$env:Path = "$(Split-Path $vswhere);$env:Path"
Import-Module (Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null

$kits = "${env:ProgramFiles(x86)}\Windows Kits\10"
$ver = (Get-ChildItem "$kits\Include" -Directory | Where-Object { Test-Path "$($_.FullName)\km\portcls.h" } |
        Sort-Object Name -Descending | Select-Object -First 1).Name
if (-not $ver) { throw 'WDK (km\portcls.h) not found' }
$inc = "$kits\Include\$ver"
$lib = "$kits\Lib\$ver\km\x64"
Write-Host "WDK $ver"

# ---- compile -----------------------------------------------------------------------------
$opt = if ($DebugBuild) { '/Od' } else { '/O2' }
$cflags = @('/nologo', '/c', '/kernel', '/W4', '/WX', $opt, '/Zi', '/GS', '/Gy', '/GF', '/Zp8', '/GR-', '/EHs-c-',
    '/std:c++17', '/Zc:wchar_t', '/Zc:threadSafeInit-', '/Zc:sizedDealloc-', '/Qspectre', '/guard:cf',
    '/D_AMD64_', '/DAMD64', '/D_WIN64', '/DNTDDI_VERSION=0x0A000008', '/D_WIN32_WINNT=0x0A00', '/DWINVER=0x0A00',
    '/DPOOL_ZERO_DOWN_LEVEL_SUPPORT', '/DKERNEL', '/DDEPRECATE_DDK_FUNCTIONS=1',
    "/I$inc\km", "/I$inc\shared", "/I$inc\km\crt", "/Fd$out\micpickvad.pdb")
$objs = @()
foreach ($f in 'adapter', 'wave', 'topology') {
    & cl.exe @cflags "/Fo$out\$f.obj" "$src\src\$f.cpp"
    if ($LASTEXITCODE) { throw "compile failed: $f.cpp" }
    $objs += "$out\$f.obj"
}

# ---- link --------------------------------------------------------------------------------
& link.exe /nologo /DRIVER /SUBSYSTEM:NATIVE,10.00 /ENTRY:GsDriverEntry /NODEFAULTLIB /MACHINE:X64 `
    /RELEASE /DEBUG /OPT:REF /OPT:ICF /INCREMENTAL:NO /NXCOMPAT /DYNAMICBASE /guard:cf /SECTION:INIT,d `
    "/PDB:$out\micpickvad.pdb" "/OUT:$pkg\micpickvad.sys" @objs `
    "$lib\BufferOverflowFastFailK.lib" "$lib\ntoskrnl.lib" "$lib\hal.lib" "$lib\portcls.lib" "$lib\ks.lib" `
    "$lib\libcntpr.lib"
if ($LASTEXITCODE) { throw 'link failed' }

Copy-Item "$src\micpickvad.inf" $pkg -Force

# ---- catalog -----------------------------------------------------------------------------
Remove-Item "$pkg\micpickvad.cat" -ErrorAction SilentlyContinue
& "$kits\bin\$ver\x86\Inf2Cat.exe" "/driver:$pkg" /os:10_X64 /uselocaltime | Out-Host
if ($LASTEXITCODE) { throw 'Inf2Cat failed' }

# ---- test signing ------------------------------------------------------------------------
$cert = Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert | Where-Object Subject -eq 'CN=MicPick Test' |
        Sort-Object NotAfter -Descending | Select-Object -First 1
if (-not $cert) {
    $cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=MicPick Test' -KeyUsage DigitalSignature `
        -KeyAlgorithm RSA -KeyLength 3072 -HashAlgorithm SHA256 -NotAfter (Get-Date).AddYears(5) `
        -CertStoreLocation Cert:\CurrentUser\My
    Write-Host "Created test certificate $($cert.Thumbprint)"
}
Export-Certificate -Cert $cert -FilePath "$pkg\micpick-test.cer" | Out-Null
$signtool = "$kits\bin\$ver\x64\signtool.exe"
& $signtool sign /q /fd sha256 /sha1 $cert.Thumbprint "$pkg\micpickvad.sys" "$pkg\micpickvad.cat"
if ($LASTEXITCODE) { throw 'signing failed' }

Write-Host "Driver package: $pkg"
Get-ChildItem $pkg | Select-Object Name, Length | Format-Table -AutoSize | Out-Host
