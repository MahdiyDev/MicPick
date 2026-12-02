<p align="center">
  <img src="docs/assets/logo.png" width="96" alt="MicPick logo">
</p>

<h1 align="center">MicPick</h1>

<p align="center">Use your Android phone as a microphone for Windows. It runs over Bluetooth and works fully offline.</p>

<p align="center">
  <img src="docs/assets/windows.png" height="420" alt="MicPick for Windows">
  &nbsp;&nbsp;
  <img src="docs/assets/android.png" height="420" alt="MicPick for Android">
</p>

## Features

- **Bluetooth only.** No Wi-Fi, no internet, no account.
- **A real Windows microphone.** "MicPick Microphone" works in Discord, Zoom, Teams, OBS and any other app.
- **Three inputs.** Phone microphone, phone audio (music, videos, games; Android 10+), or both, each with its own volume slider.
- **Listen on the PC.** Hear the microphone, the phone audio or both through the PC's speakers or headphones.
- **Low latency.** About 30 ms from phone to PC (measured at 24 kHz). It reconnects automatically and keeps streaming with the screen off.
- **Audio:** 16-bit PCM at 16–48 kHz, rumble filter, mic boost and WAV recording.
- **English, Русский, Oʻzbekcha,** plus a step-by-step tutorial.

## Install

1. **Windows 10/11 (x64):** run `MicPick-<version>.msi`.
2. **Android 8+:** install `MicPick-<version>.apk`.
3. Pair the phone with the PC in Bluetooth settings.
4. Open MicPick on both devices. On the phone, tap **Connect**, then **Start mic**.
5. In your app, choose **MicPick Microphone** as the input.

> **Secure Boot.** The current driver is test-signed. It loads only with Secure Boot off and Windows test mode on:
> `msiexec /i MicPick-<version>.msi ENABLETESTMODE=1`, then restart.
> Running with Secure Boot on needs a Microsoft-signed driver. See [docs/DRIVER.md](docs/DRIVER.md).
> **Fallback:** if [VB-CABLE](https://vb-audio.com/Cable/) is installed, MicPick sends the audio there automatically whenever its
> own driver cannot load. In your app, choose **CABLE Output** as the microphone. This works with Secure Boot on.

## Build

You need Visual Studio 2022 Build Tools (C++), the Windows SDK and WDK 10.0.26100, CMake, Ninja, JDK 17,
Android SDK 35, the .NET 8 SDK and WiX 5.

```powershell
.\scripts\build-installer.ps1              # Windows app + driver + MSI  -> dist\
cd android; .\gradlew.bat assembleRelease  # APK (release key: docs/BUILD_AND_TEST.md)
```

Tests: `.\scripts\build-windows.ps1` (C++) and `.\gradlew.bat testDebugUnitTest` (Android).

## How it works

```
Phone mic ─► PCM16 ─► Bluetooth RFCOMM ─► PC app ─► filter + resample ─► micpickvad.sys ─► Windows input
            (AudioRecord)   (MicPick protocol)                                 (PortCls WaveRT driver)
```

| Folder | Contents |
|---|---|
| `android/` | Kotlin + Jetpack Compose app |
| `windows/` | C++20 Win32 app, kernel driver, MSI |
| `protocol/` | Wire protocol spec and shared test vectors |
| `docs/` | [Architecture](docs/ARCHITECTURE.md) · [Protocol](protocol/PROTOCOL.md) · [Driver](docs/DRIVER.md) · [Build & test](docs/BUILD_AND_TEST.md) · [Measurements](docs/MEASUREMENTS.md) |
