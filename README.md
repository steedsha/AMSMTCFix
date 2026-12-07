# AMSMTCFix

<p>
  <strong>简体中文</strong> | <a href="README_EN.md">English</a>
</p>

轻量级 **Apple Music for Windows（Microsoft Store / MSIX 版）** SMTC 修复插件。  
在进程内原地修复 Apple Music 原生 SMTC 输出，让所有读取 Windows 系统媒体控制（SMTC）的第三方软件（桌面歌词、状态栏/媒体浮层、Rainmeter、Discord Rich Presence、硬件副屏等）**无需针对 Apple Music 做特殊适配即可正常使用**。

---

## 解决什么问题

Windows 版 Apple Music 原生 SMTC 存在多项长期缺陷，AMSMTCFix 从源头原地修复：

1. **消除整秒截断、约 1.6 秒滞后与后台卡死**
   - 原生 `SMTC_Player` 会将播放进度与总时长截断为整数秒，且在窗口退到后台后容易停止推送更新。
   - 插件直接读取同进程 `AMP.Services.Player` 的毫秒级 `CurrentPosition` 与 `Duration` 推送给原生 SMTC，并屏蔽原生滞后截断覆盖。
2. **补齐原生 SMTC 进度跳转（Seek）能力**
   - 原生 Apple Music 未注册 `PlaybackPositionChangeRequested`，导致所有 SMTC 客户端均无法拖动进度条或点歌词跳转（`IsPlaybackPositionEnabled = false`）。
   - 插件注册标准 WinRT Seek 回调并转发至内部播放器的 `SetPositionAsync`，同时自动拦截电台直播流等不可跳转曲目并钳制合法范围。
3. **修复播放 / 暂停状态与按钮标志同步**
   - 实时以 `IPlayerState` 同步 SMTC `PlaybackStatus` 及 `IsPlayEnabled` / `IsPauseEnabled`，减少后台切态后的控制失灵。
4. **拆分折叠的 `Artist — Album` 元数据与清理空闲占位符**
   - 自动将 Apple Music 写入 `Artist` 的 `"歌手 — 专辑"` 拆回规范的 `Artist` 与 `AlbumTitle` 字段，并清理空闲时的 `"未在播放"` / `"Not Playing"` 占位标题。

---

## 架构与兼容性特点

- **零外部第三方依赖**：纯 C++20 + 标准 Windows SDK（启用 `/guard:cf` 控制流防护与静态 CRT `/MT`），无需安装 Windhawk。
- **与 `AMExclusive` 完全共存**：仅注入 UI 进程 `AppleMusic.exe`，**不接触 `AMPLibraryAgent.exe`、WASAPI 音频管线或解码器**。
- **免管理员、零常驻后台**：安装到当前用户隔离目录 `%LOCALAPPDATA%\AMSMTCFix`，通过用户级计划任务监听 `Microsoft-Windows-AppModel-Runtime/Admin` EventID `201`，**仅随 Apple Music 启动而运行，随 Apple Music 关闭自动退出**，空闲时 0% CPU。
- **热装热卸**：安装与卸载均无需强杀 Apple Music 进程。
- **下游软件联动信号**：生效期间暴露本地命名事件 `Local\AMSMTCFix_Active`。若你使用的歌词软件（如 OverLyrics、Lyricify 等）此前内置了针对 Apple Music 的 `+1.4s ~ +1.6s` 滞后补偿，请在对应软件中将 Apple Music 同步偏移归零/抵消，或由软件检测该事件自动切换为标准模式。

> **关于音量调节的说明**：Windows SMTC 协议本身不提供音量控制接口，单应用音量属于 WASAPI 混音器范畴，本插件不修改音频混音路径。

---

## 已验证环境

- Windows 11 x64
- Apple Music for Windows（Microsoft Store 版）：
  - 文件版本 `1.7.0.155`（包 `AppleInc.AppleMusicWin_1.1792.39681.0_x64__nzyj5cx40ttqa`）实机验证通过
  - ABI 探测表同时兼容 `1.6.4.90` 世代 IID
- 若未来 Apple Music 大版本更新变更私有 WinRT IID，插件会自动安全降级（不崩溃；元数据拆分与空闲清理继续生效，时间轴透传原生）。

---

## 从源码编译

前置要求：Windows 10/11 x64、Visual Studio 2022 C++ Build Tools（MSVC x64）与 Windows 10/11 SDK。

```powershell
.\build.ps1
```

编译产物位于 `build\`：
- `amsmtcfix.dll` — 注入 `AppleMusic.exe` 的核心修复模块
- `amsmtcfix-broker.exe` — 随 Apple Music 启停的无窗口伴生加载器
- `amsmtcfix-ctl.exe` — 命令行诊断与实机验证工具（`monitor` / `test-controls` / `inject` / `stop`）
- `test_logic.exe` — 核心逻辑单元测试（构建时自动执行）

---

## 安装、配置与卸载

### 安装（无需管理员权限）
双击 `scripts\Install.cmd` 或运行：
```powershell
.\scripts\Install.ps1
```
- 安装目录：`%LOCALAPPDATA%\AMSMTCFix`
- 若 Apple Music 当前已在运行，将立即热挂载生效。

### 可选配置
编辑 `%LOCALAPPDATA%\AMSMTCFix\amsmtcfix.ini`（修改后重启 Apple Music 生效）：
```ini
[fix]
; 可选时间轴微调偏移（毫秒，默认 0）
offset_ms=0
; 是否启用原生 SMTC 跳转进度（1=开启，0=关闭）
enable_seek=1
; 是否拆分 "Artist — Album" 并清理空闲占位标题（1=开启，0=关闭）
fix_metadata=1
; 本地排障日志（默认 0 关闭以保护播放隐私，设为 1 时写入用户 Temp 目录）
log=0
```

### 卸载
可在 **Windows 设置 > 应用 > 已安装的应用** 中卸载 **AMSMTCFix**，或运行：
```powershell
.\scripts\Uninstall.ps1
```

---

## 安全与杀毒软件说明

- 本项目**完全不联网**、不收集或上传任何数据、默认不记录任何本地播放日志。
- 伴生加载器仅在通过 Windows AppModel 包家族 API 与文件索引双重校验确认为官方 Apple Music 进程后才加载 DLL，不会触碰其他进程。
- 由于伴生程序使用标准进程模块加载机制（`CreateRemoteThread` + `LoadLibraryW`），**未进行代码签名**的本地编译产物可能被 Windows Defender 或第三方杀毒软件误报，请自行从源码审阅并本地编译使用。

---

## 协议与免责声明

- 本项目源码基于 [MIT License](LICENSE) 开源。
- **非官方声明**：AMSMTCFix 是一个独立、非官方的开源社区项目，与 Apple Inc. 没有任何隶属、合作、授权或背书关系。Apple Music 是 Apple Inc. 的注册商标。
- **不涉及 DRM / 版权规避**：本项目不分发任何 Apple 软件或二进制文件，不解密、截取、录制或修改任何音视频媒体数据，不绕过 FairPlay / PlayReady 或任何数字版权管理（DRM）与订阅验证机制。
- **按“现状”提供（AS-IS）**：本项目按现状提供，不附带任何明示或暗示的担保（包括但不限于适销性、特定用途适用性及不侵权保证）。软件依赖未公开的进程内 WinRT 接口，Apple Music 更新后可能随时失效或表现异常。
- **风险自负**：在任何情况下，作者或贡献者均不对因使用、无法使用或卸载本软件所直接或间接导致的任何损失（包括但不限于程序崩溃、数据丢失、系统异常或第三方服务条款争议）承担任何责任。使用前请充分评估并自行承担全部风险。
