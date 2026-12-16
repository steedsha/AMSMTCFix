# AMSMTCFix

<p>
  <strong>English</strong> | <a href="README_ZH.md">简体中文</a>
</p>

In-process **SMTC** fixer for **Apple Music on Windows** (Microsoft Store / MSIX). Fixes Apple Music's native SMTC output so any third-party SMTC client (lyrics apps, flyouts, Rainmeter, Discord RPC, etc.) works out of the box without Apple-specific workarounds.

## Key Features

- **Accurate timeline**: Millisecond-precision position & duration from in-process `AMP.Services.Player`; removes whole-second truncation, ~1.6 s lag, and background freezes.
- **Native Seek**: Registers `PlaybackPositionChangeRequested` (`IsPlaybackPositionEnabled = true`) and forwards validated seeks to `SetPositionAsync` (rejects live streams, clamps bounds).
- **Reliable playback state**: Syncs `PlaybackStatus` and `IsPlayEnabled` / `IsPauseEnabled` from `IPlayerState`.
- **Clean metadata**: Splits folded `"Artist — Album"` into `Artist` and `AlbumTitle`, and clears idle `"Not Playing"` / `"未在播放"` placeholders.
- **Zero deps, no admin, no idle daemon**: Pure C++20 + Windows SDK (`/guard:cf`, `/MT`). Installs to `%LOCALAPPDATA%\AMSMTCFix` via a user-level EventID `201` task—starts with Apple Music, exits with Apple Music (0% idle CPU), hot attach/unload without killing Apple Music.
- **Coexists with `AMExclusive`**: Injects into `AppleMusic.exe` only; never touches `AMPLibraryAgent.exe` or WASAPI audio pipelines. (Windows SMTC has no volume API.)
- **Downstream signal**: Signals `Local\AMSMTCFix_Active` while active so lyrics apps (e.g. OverLyrics, Lyricify) can disable Apple-specific lag offsets.

## Compatibility

- Windows 10/11 x64, Apple Music for Windows (MSIX).
- Verified on `1.7.3.57` (`AppleInc.AppleMusicWin_1.1795.14597.0_x64__nzyj5cx40ttqa`); ABI table also includes `1.7.0.155` and `1.6.4.90`. Degrades safely without crashing if future updates change internal IIDs.

## Usage

- **Install** (no admin): Download the latest release zip, extract, and run `Install.cmd` (or `.\scripts\Install.ps1` after building). Attaches immediately if Apple Music is running.
- **Config**: `%LOCALAPPDATA%\AMSMTCFix\amsmtcfix.ini` (`offset_ms=0`, `enable_seek=1`, `fix_metadata=1`, `log=0`). Restart Apple Music after edits.
- **Uninstall**: **Windows Settings > Apps > Installed apps > AMSMTCFix**, or run `Uninstall.cmd` / `Uninstall.ps1`.
- **Build from source** (MSVC 2022 x64 + Windows SDK): `.\build.ps1` (outputs in `build\`, runs unit tests automatically).

## Security & Antivirus Notes

- **Zero network activity**: Makes no network requests, collects no telemetry, and disables local playback logging by default.
- **Strict target verification**: The broker verifies the target `AppleMusic.exe` against the registered Windows AppModel package family and file identity before loading the DLL.
- **Antivirus false positives**: Because the companion loader uses standard remote DLL loading (`CreateRemoteThread` + `LoadLibraryW`), unsigned builds may trigger heuristic warnings in Windows Defender or third-party antivirus software. Review the source and build locally before use.

## License & Disclaimer

- Licensed under the [MIT License](LICENSE).
- **Unofficial project**: `AMSMTCFix` is an independent, unofficial open-source project. It is not affiliated with, endorsed by, or sponsored by Apple Inc. Apple Music is a trademark of Apple Inc.
- **No DRM bypass or redistribution**: This project does not distribute Apple software or binaries, does not capture, decrypt, record, or alter audio/video streams, and does not bypass FairPlay, PlayReady, or any DRM or subscription checks.
- **Provided "AS IS"**: This software is provided as-is without warranty of any kind, express or implied. Because it interacts with undocumented in-process WinRT interfaces, future Apple Music or Windows updates may break functionality or cause unexpected behavior.
- **Use at your own risk**: In no event shall the authors or contributors be liable for any direct, indirect, incidental, or consequential damages arising out of the use of, or inability to use, this software. You assume all responsibility and risk when installing or running it.
