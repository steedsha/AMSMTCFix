# AMSMTCFix

<p>
  <a href="README.md">简体中文</a> | <strong>English</strong>
</p>

A lightweight in-process **SMTC (System Media Transport Controls)** fixer for **Apple Music on Windows** (Microsoft Store / MSIX).  
Fixes Apple Music's native SMTC output in place so any SMTC consumer (desktop lyrics, flyouts, Rainmeter, Discord Rich Presence, hardware screens, etc.) works cleanly **without Apple-specific workarounds**.

---

## What It Fixes

1. **Millisecond-accurate timeline, no ~1.6 s lag, no background freeze**
   - Apple Music's native `SMTC_Player` truncates playback position and duration to whole seconds and frequently stops updating SMTC while backgrounded.
   - `AMSMTCFix` reads millisecond-accurate `CurrentPosition` and `Duration` from the in-process `AMP.Services.Player` object and publishes clean updates directly to the native SMTC session.
2. **Native SMTC Seek support (`IsPlaybackPositionEnabled = true`)**
   - Apple Music never registers a `PlaybackPositionChangeRequested` handler, leaving seeking disabled across all SMTC clients.
   - `AMSMTCFix` registers the standard WinRT seek callback and forwards validated seek requests to `SetPositionAsync` (rejecting non-seekable/live radio streams and clamping bounds).
3. **Reliable Play / Pause state synchronization**
   - Keeps SMTC `PlaybackStatus` and `IsPlayEnabled` / `IsPauseEnabled` continuously synchronized with `IPlayerState`, even when Apple Music is minimized or in the background.
4. **Clean `Artist` / `AlbumTitle` metadata & idle placeholder cleanup**
   - Splits Apple Music's folded `"Artist — Album"` string into separate `Artist` and `AlbumTitle` SMTC fields and clears localized `"Not Playing"` / `"未在播放"` placeholder titles when idle.

---

## Architecture & Compatibility

- **Zero external dependencies**: Plain C++20 + Windows SDK (built with `/guard:cf` and static CRT `/MT`). No Windhawk required.
- **Coexists cleanly with `AMExclusive`**: Injects only into `AppleMusic.exe` and **never touches `AMPLibraryAgent.exe`, WASAPI audio pipelines, or decoders**.
- **No admin privileges & no idle background daemon**: Installs into the per-user isolated folder `%LOCALAPPDATA%\AMSMTCFix` and uses a user-level Task Scheduler trigger (`Microsoft-Windows-AppModel-Runtime/Admin`, EventID `201`). The companion broker starts only when Apple Music launches and exits automatically when Apple Music closes (0% CPU while waiting).
- **Hot attach & hot unload**: Installing or uninstalling does not require killing Apple Music.
- **Cooperative detection for downstream apps**: While active, `AMSMTCFix` signals the named event `Local\AMSMTCFix_Active`. Apps that ship built-in Apple Music lag workarounds (such as OverLyrics or Lyricify) should zero out their Apple Music sync offset or check this event to switch back to standard zero-lag SMTC handling.

> **Note on volume control**: Windows SMTC does not define a volume control API; per-app volume belongs to the WASAPI audio mixer and is intentionally untouched by this project.

---

## Verified Environment

- Windows 11 x64
- Apple Music for Windows (Microsoft Store):
  - Verified on file version `1.7.0.155` (`AppleInc.AppleMusicWin_1.1792.39681.0_x64__nzyj5cx40ttqa`)
  - ABI table also carries `1.6.4.90` IIDs
- If a future Apple Music update changes private WinRT IIDs, `AMSMTCFix` degrades safely without crashing (metadata cleanup keeps working; native timeline passes through).

---

## Building from Source

Requirements: Windows 10/11 x64, Visual Studio 2022 C++ Build Tools (MSVC x64), and Windows 10/11 SDK.

```powershell
.\build.ps1
```

Artifacts in `build\`:
- `amsmtcfix.dll` — in-process SMTC fixer loaded into `AppleMusic.exe`
- `amsmtcfix-broker.exe` — windowless Event-201 companion loader
- `amsmtcfix-ctl.exe` — CLI diagnostic & live test tool (`monitor` / `test-controls` / `inject` / `stop`)
- `test_logic.exe` — unit tests for metadata & timeline logic (run automatically during build)

---

## Install, Configure & Uninstall

### Install (no admin required)
Double-click `scripts\Install.cmd` or run:
```powershell
.\scripts\Install.ps1
```
- Install path: `%LOCALAPPDATA%\AMSMTCFix`
- Attaches immediately if Apple Music is already running.

### Configuration
Edit `%LOCALAPPDATA%\AMSMTCFix\amsmtcfix.ini` (restart Apple Music to apply):
```ini
[fix]
; Optional timeline offset in milliseconds (default 0)
offset_ms=0
; Enable native SMTC seek support (1 = on, 0 = off)
enable_seek=1
; Split "Artist — Album" and clear idle placeholders (1 = on, 0 = off)
fix_metadata=1
; Local diagnostic logging (0 = off by default for privacy, 1 = write to Temp)
log=0
```

### Uninstall
Uninstall **AMSMTCFix** from **Windows Settings > Apps > Installed apps**, or run:
```powershell
.\scripts\Uninstall.ps1
```

---

## Security & Antivirus Notes

- **Zero network activity**: Makes no network requests, collects no telemetry, and disables local playback logging by default.
- **Strict target verification**: The broker verifies the target `AppleMusic.exe` against the registered Windows AppModel package family and file identity before loading the DLL.
- **Antivirus false positives**: Because the companion loader uses standard remote DLL loading (`CreateRemoteThread` + `LoadLibraryW`), unsigned local builds may trigger heuristic warnings in Windows Defender or third-party antivirus software. Review the source and build locally before use.

---

## License & Disclaimer

- Licensed under the [MIT License](LICENSE).
- **Unofficial project**: `AMSMTCFix` is an independent, unofficial open-source project. It is not affiliated with, endorsed by, or sponsored by Apple Inc. Apple Music is a trademark of Apple Inc.
- **No DRM bypass or redistribution**: This project does not distribute Apple software or binaries, does not capture, decrypt, record, or alter audio/video streams, and does not bypass FairPlay, PlayReady, or any DRM or subscription checks.
- **Provided "AS IS"**: This software is provided as-is without warranty of any kind, express or implied. Because it interacts with undocumented in-process WinRT interfaces, future Apple Music or Windows updates may break functionality or cause unexpected behavior.
- **Use at your own risk**: In no event shall the authors or contributors be liable for any direct, indirect, incidental, or consequential damages arising out of the use of, or inability to use, this software. You assume all responsibility and risk when installing or running it.
