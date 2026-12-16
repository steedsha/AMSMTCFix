# AMSMTCFix

<p>
  <a href="README.md">English</a> | <strong>简体中文</strong>
</p>

**Apple Music for Windows（Microsoft Store / MSIX 版）** 原地 SMTC 修复插件。直接修正 Apple Music 原生 SMTC 输出，让各类第三方 SMTC 客户端（桌面歌词、媒体浮层、Rainmeter、Discord RPC 等）无需特殊适配即可正常使用。

## 核心功能与特性

- **毫秒级时间轴**：读取同进程 `AMP.Services.Player` 的毫秒进度与总时长，消除整秒截断、约 1.6 秒滞后与后台卡死。
- **补齐原生 Seek**：注册 `PlaybackPositionChangeRequested`（`IsPlaybackPositionEnabled = true`）并转发合法跳转至 `SetPositionAsync`（自动拦截电台直播流并钳制边界）。
- **状态同步**：以 `IPlayerState` 实时同步 `PlaybackStatus` 与 `IsPlayEnabled` / `IsPauseEnabled`。
- **元数据清理**：将折叠的 `"歌手 — 专辑"` 拆回规范的 `Artist` / `AlbumTitle`，并清除空闲时的 `"未在播放"` / `"Not Playing"` 占位标题。
- **零依赖、免管理员、零常驻**：纯 C++20 + Windows SDK（`/guard:cf`、`/MT`）；安装至 `%LOCALAPPDATA%\AMSMTCFix`，由用户级 EventID `201` 计划任务触发——随 Apple Music 启停（空闲 0% CPU），热装热卸不杀进程。
- **与 `AMExclusive` 共存**：仅注入 `AppleMusic.exe`，不触碰 `AMPLibraryAgent.exe` 或 WASAPI 音频管线。（Windows SMTC 协议本身不含音量接口。）
- **下游联动信号**：运行期间暴露 `Local\AMSMTCFix_Active` 事件，供歌词软件（如 OverLyrics、Lyricify）自动或手动取消 Apple Music 滞后补偿。

## 兼容环境

- Windows 10/11 x64，Apple Music for Windows（Microsoft Store / MSIX 版）。
- 已在 `1.7.3.57`（`AppleInc.AppleMusicWin_1.1795.14597.0_x64__nzyj5cx40ttqa`）实机验证通过，同时兼容 `1.7.0.155` 与 `1.6.4.90` IID；未来更新若变更内部接口会自动安全降级不崩溃。

## 使用方法

- **安装**（免管理员）：下载 Release 压缩包解压后运行 `Install.cmd`（或源码编译后运行 `.\scripts\Install.ps1`）；若 Apple Music 已打开会立即热挂载。
- **配置**：`%LOCALAPPDATA%\AMSMTCFix\amsmtcfix.ini`（`offset_ms=0`、`enable_seek=1`、`fix_metadata=1`、`log=0`），修改后重启 Apple Music 生效。
- **卸载**：**Windows 设置 > 应用 > 已安装的应用 > AMSMTCFix**，或运行 `Uninstall.cmd` / `Uninstall.ps1`。
- **源码编译**（MSVC 2022 x64 + Windows SDK）：运行 `.\build.ps1`（产物在 `build\`，自动执行单元测试）。

## 安全与杀毒软件说明

- 本项目**完全不联网**、不收集或上传任何数据、默认不记录任何本地播放日志。
- 伴生加载器仅在通过 Windows AppModel 包家族 API 与文件索引双重校验确认为官方 Apple Music 进程后才加载 DLL，不会触碰其他进程。
- 由于伴生程序使用标准进程模块加载机制（`CreateRemoteThread` + `LoadLibraryW`），**未进行代码签名**的产物可能被 Windows Defender 或第三方杀毒软件误报，请自行从源码审阅并本地编译使用。

## 协议与免责声明

- 本项目源码基于 [MIT License](LICENSE) 开源。
- **非官方声明**：AMSMTCFix 是一个独立、非官方的开源社区项目，与 Apple Inc. 没有任何隶属、合作、授权或背书关系。Apple Music 是 Apple Inc. 的注册商标。
- **不涉及 DRM / 版权规避**：本项目不分发任何 Apple 软件或二进制文件，不解密、截取、录制或修改任何音视频媒体数据，不绕过 FairPlay / PlayReady 或任何数字版权管理（DRM）与订阅验证机制。
- **按“现状”提供（AS-IS）**：本项目按现状提供，不附带任何明示或暗示的担保（包括但不限于适销性、特定用途适用性及不侵权保证）。软件依赖未公开的进程内 WinRT 接口，Apple Music 更新后可能随时失效或表现异常。
- **风险自负**：在任何情况下，作者或贡献者均不对因使用、无法使用或卸载本软件所直接或间接导致的任何损失（包括但不限于程序崩溃、数据丢失、系统异常或第三方服务条款争议）承担任何责任。使用前请充分评估并自行承担全部风险。
