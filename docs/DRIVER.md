# MicPick Virtual Microphone Driver (`micpick-vad.sys`): Plan, Installation & Signing

> **Status:** implemented (`windows/driver`), builds cleanly with `/W4 /WX`, catalog and test signature
> are created, InfVerif `/u` reports VALID, and the PE is HVCI-compatible (no RWX sections, NX, CFG).
> **Not yet loaded on a real system.** That needs test signing (Secure Boot off).
> ARCHITECTURE.md §4 explains why a driver is required.
>
> Build: `scripts\build-driver.ps1`. Then, as Administrator: `scripts\enable-testsigning.ps1` → reboot →
> `scripts\install-driver.ps1`. Remove with `scripts\uninstall-driver.ps1` (also works in Safe Mode).
>
> Known InfVerif `/w` finding: the INF writes the endpoint name ("MicPick Microphone") under
> `HKLM\...\MediaCategories`, which strict DCH isolation disallows. This is fine for test signing. It must be
> revisited before attestation signing (alternative: drop the custom name and use the default "Microphone").

## 1. Project layout (Phase 4)
```
windows/driver/
  micpick-vad.vcxproj         # WDK KMDF-less PortCls driver, MSBuild, toolset WindowsKernelModeDriver10.0
  micpick-vad.inf             # Root-enumerated MEDIA class device ROOT\MicPickVAD
  src/adapter.cpp             # DriverEntry, AddDevice, StartDevice, IRP hooks, control interface
  src/minwavert.cpp/.h        # IMiniportWaveRT: capture-only filter, pin data ranges (48k/44.1k s16 mono)
  src/minwavertstream.cpp/.h  # IMiniportWaveRTStream: timer DPC, position, ring → cyclic buffer copy
  src/mintopo.cpp/.h          # IMiniportTopology: bridge pin KSNODETYPE_MICROPHONE, volume/mute nodes
  src/ringbuffer.h            # Fixed nonpaged SPSC ring (~500 ms), lock-free
  include/micpick_ioctl.h     # Shared with user mode: interface GUID, IOCTL codes, structs
```
Structure and KS descriptors follow the WDK **SysVAD** sample (Microsoft Windows-driver-samples,
MIT licence). Only the capture path is kept: no render, no offload, no keyword spotter, no Bluetooth/USB sideband.

## 2. User-mode ↔ driver interface
| IOCTL (METHOD_BUFFERED, FILE_WRITE_ACCESS) | Input | Output |
|---|---|---|
| `IOCTL_MICPICK_GET_INFO` | — | version, supported formats, ring size |
| `IOCTL_MICPICK_SET_FORMAT` | sample rate (48000/44100) | — |
| `IOCTL_MICPICK_WRITE` | ≤ 4800 PCM16 samples | frames accepted, ring fill |
| `IOCTL_MICPICK_GET_STATUS` | — | ring fill, underruns, overruns, whether a client app is capturing |

* The device interface is registered with `IoRegisterDeviceInterface` on the PDO, using a private GUID.
  The SDDL is `D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;IU)`, which grants access to SYSTEM, Administrators and interactive users.
* Only one writer handle is allowed at a time. Every length is validated, and the driver never trusts user pointers (buffered I/O).
* With no writer, or when the ring runs empty, the capture stream outputs silence. The endpoint never disappears.

## 3. Development installation (test-signed)
**Do this on a test PC or VM first.** A kernel driver bug causes a bug check.

1. Disable Secure Boot in the UEFI firmware. Test-signed drivers cannot load with Secure Boot on.
2. Enable test signing (elevated): `bcdedit /set testsigning on`, then reboot.
   A "Test Mode" watermark appears on the desktop.
3. Create a test certificate once (elevated PowerShell):
   ```powershell
   $c = New-SelfSignedCertificate -Type CodeSigningCert -Subject "CN=MicPick Test" -CertStoreLocation Cert:\CurrentUser\My
   Export-Certificate -Cert $c -FilePath micpick-test.cer
   Import-Certificate -FilePath micpick-test.cer -CertStoreLocation Cert:\LocalMachine\Root
   Import-Certificate -FilePath micpick-test.cer -CertStoreLocation Cert:\LocalMachine\TrustedPublisher
   ```
4. Build the driver with MSBuild (x64 Release). The build runs `Inf2Cat` and signs the `.sys` and `.cat`
   with `signtool sign /fd sha256 /n "MicPick Test"`.
5. Install the root-enumerated device (elevated). `devcon.exe` ships in the WDK `Tools\x64` folder:
   `devcon install micpick-vad.inf Root\MicPickVAD`
6. Check that **Settings → System → Sound → Input** lists "MicPick Microphone".
7. Uninstall with `devcon remove Root\MicPickVAD`, then `pnputil /delete-driver oemNN.inf /uninstall`.

The Phase 6 installer replaces devcon with SetupAPI calls (`SetupDiCreateDeviceInfo` +
`DIF_REGISTERDEVICE` + `UpdateDriverForPlugAndPlayDevices`).

## 4. Production signing (required to distribute)
On 64-bit Windows 10 1607+ with Secure Boot, a new kernel driver loads **only if Microsoft signed it**:
* **Attestation signing** (minimum): get an **EV code-signing certificate** (roughly USD 300–600/year)
  and register a Windows Hardware Dev Center (Partner Center) account with it. Then submit a CAB with the
  `.sys`/`.inf`/`.pdb`, signed with the EV certificate. Microsoft returns a signed package that loads on
  Windows 10 and 11 client editions. It is not valid for Windows Server.
* **WHQL** (optional): pass the HLK audio tests to get the "Windows certified" signature and Windows
  Update distribution.
* Self-signed or ordinary OV certificates **do not** work for kernel drivers on Secure Boot systems.
  Disabling Secure Boot or enabling test mode is acceptable only for development.

## 5. Verification plan (Phase 4 exit criteria)
* Driver Verifier (standard flags + DDI compliance) enabled during all testing; CodeQL driver queries clean.
* The endpoint appears in Settings → Input, `mmsys.cpl` → Recording, and the WASAPI enumeration.
* Discord, OBS, Zoom and Teams can select it. A 48 kHz test tone from the synthetic mode arrives intact
  (spectral check of an OBS recording).
* 8-hour run with no underrun growth, plus sleep/resume, plus app crash or restart while capture is open.
