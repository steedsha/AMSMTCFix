#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>

using namespace winrt;
using namespace Windows::Media::Control;

namespace {

int64_t NowUnixMs() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return static_cast<int64_t>(u.QuadPart / 10000ULL) - 11644473600000LL;
}

int64_t WinRtDateTimeToUnixMs(Windows::Foundation::DateTime dt) {
    int64_t ticks = dt.time_since_epoch().count();
    if (ticks <= 0) return 0;
    return ticks / 10000LL - 11644473600000LL;
}

std::string WStrToUtf8(std::wstring_view ws) {
    if (ws.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), n, nullptr, nullptr);
    return out;
}

DWORD FindAppleMusicPid() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{ sizeof(pe) };
    DWORD found = 0;
    DWORD ownSession = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &ownSession);
    if (Process32FirstW(snap, &pe)) {
        do {
            DWORD s = 0;
            if (_wcsicmp(pe.szExeFile, L"AppleMusic.exe") == 0 &&
                ProcessIdToSessionId(pe.th32ProcessID, &s) && s == ownSession) {
                found = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

bool IsActive() {
    HANDLE h = OpenEventW(SYNCHRONIZE, FALSE, L"Local\\AMSMTCFix_Active");
    if (!h) return false;
    bool signaled = (WaitForSingleObject(h, 0) == WAIT_OBJECT_0);
    CloseHandle(h);
    return signaled;
}

int CmdStop() {
    HANDLE hStop = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\AMSMTCFix_Stop");
    if (!hStop) {
        printf("AMSMTCFix is not running (no stop event).\n");
        return 0;
    }
    SetEvent(hStop);
    CloseHandle(hStop);
    for (int i = 0; i < 50; ++i) {
        if (!IsActive()) {
            printf("AMSMTCFix cleanly stopped and unloaded.\n");
            return 0;
        }
        Sleep(50);
    }
    printf("Warning: AMSMTCFix active event still present after timeout.\n");
    return 1;
}

int CmdInject(const std::wstring& dllPath) {
    if (IsActive()) {
        printf("AMSMTCFix is already active.\n");
        return 0;
    }
    // Clear any stale stop event before injecting.
    if (HANDLE hStop = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\AMSMTCFix_Stop")) {
        ResetEvent(hStop);
        CloseHandle(hStop);
    }

    DWORD pid = FindAppleMusicPid();
    if (!pid) {
        printf("AppleMusic.exe not running.\n");
        return 1;
    }
    HANDLE proc = OpenProcess(
        PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
        FALSE, pid);
    if (!proc) {
        printf("OpenProcess(%lu) failed err=%lu\n", pid, GetLastError());
        return 2;
    }
    SIZE_T bytes = (dllPath.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote || !WriteProcessMemory(proc, remote, dllPath.c_str(), bytes, nullptr)) {
        printf("Alloc/Write failed err=%lu\n", GetLastError());
        if (remote) VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return 3;
    }
    auto loadLib = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
    HANDLE th = CreateRemoteThread(proc, nullptr, 0, loadLib, remote, 0, nullptr);
    if (!th) {
        printf("CreateRemoteThread failed err=%lu\n", GetLastError());
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return 4;
    }
    DWORD wait = WaitForSingleObject(th, 15000);
    DWORD exitCode = 0;
    if (wait == WAIT_OBJECT_0) GetExitCodeThread(th, &exitCode);
    CloseHandle(th);
    if (wait == WAIT_OBJECT_0) VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
    CloseHandle(proc);
    if (wait != WAIT_OBJECT_0 || exitCode == 0) {
        printf("LoadLibraryW failed wait=%lu exit=0x%08lX\n", wait, exitCode);
        return 5;
    }

    for (int i = 0; i < 40; ++i) {
        if (IsActive()) {
            printf("Injected into AppleMusic.exe (pid=%lu) and AMSMTCFix_Active is signaled.\n", pid);
            return 0;
        }
        Sleep(50);
    }
    printf("DLL loaded into pid=%lu, but AMSMTCFix_Active not yet signaled (check amsmtcfix.log).\n", pid);
    return 0;
}

int CmdMonitor(int seconds) {
    init_apartment(apartment_type::multi_threaded);
    printf("AMSMTCFix_Active=%s\n", IsActive() ? "true" : "false");

    auto mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
    GlobalSystemMediaTransportControlsSession apple{ nullptr };
    for (auto const& s : mgr.GetSessions()) {
        std::wstring aumid = s.SourceAppUserModelId().c_str();
        if (aumid.find(L"AppleMusic") != std::wstring::npos) {
            apple = s;
            break;
        }
    }
    if (!apple) {
        printf("No Apple Music SMTC session found.\n");
        return 1;
    }

    auto initInfo = apple.GetPlaybackInfo();
    auto ctrl = initInfo.Controls();
    printf("CONTROLS play=%d pause=%d toggle=%d next=%d prev=%d seek=%d\n",
        (int)ctrl.IsPlayEnabled(), (int)ctrl.IsPauseEnabled(), (int)ctrl.IsPlayPauseToggleEnabled(),
        (int)ctrl.IsNextEnabled(), (int)ctrl.IsPreviousEnabled(), (int)ctrl.IsPlaybackPositionEnabled());

    std::string lastMeta;
    int64_t lastUpd = -1;
    int ticks = seconds * 10;
    for (int i = 0; i < ticks; ++i) {
        int64_t now = NowUnixMs();
        auto props = apple.TryGetMediaPropertiesAsync().get();
        std::string meta = "title=[" + WStrToUtf8(props.Title().c_str()) +
            "] artist=[" + WStrToUtf8(props.Artist().c_str()) +
            "] album=[" + WStrToUtf8(props.AlbumTitle().c_str()) + "]";
        if (meta != lastMeta) {
            printf("META %s\n", meta.c_str());
            lastMeta = meta;
        }
        auto tl = apple.GetTimelineProperties();
        auto info = apple.GetPlaybackInfo();
        int status = static_cast<int>(info.PlaybackStatus());
        double posMs = tl.Position().count() / 10000.0;
        double endMs = tl.EndTime().count() / 10000.0;
        int64_t upd = WinRtDateTimeToUnixMs(tl.LastUpdatedTime());
        if (upd != lastUpd || i == 0 || i % 10 == 0) {
            printf("SMTC t=%lld status=%d pos=%.2fms end=%.2fms upd=%lld age=%lldms%s\n",
                static_cast<long long>(now), status, posMs, endMs,
                static_cast<long long>(upd), static_cast<long long>(now - upd),
                (upd != lastUpd ? " [NEW]" : ""));
            lastUpd = upd;
        }
        fflush(stdout);
        Sleep(100);
    }
    return 0;
}

int CmdTestControls() {
    init_apartment(apartment_type::multi_threaded);
    auto mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
    GlobalSystemMediaTransportControlsSession apple{ nullptr };
    for (auto const& s : mgr.GetSessions()) {
        std::wstring aumid = s.SourceAppUserModelId().c_str();
        if (aumid.find(L"AppleMusic") != std::wstring::npos) {
            apple = s;
            break;
        }
    }
    if (!apple) {
        printf("No Apple Music SMTC session found.\n");
        return 1;
    }

    auto info = apple.GetPlaybackInfo();
    auto c = info.Controls();
    auto tl = apple.GetTimelineProperties();
    printf("BEFORE status=%d play=%d pause=%d toggle=%d seek=%d pos=%.2fms\n",
        (int)info.PlaybackStatus(), (int)c.IsPlayEnabled(), (int)c.IsPauseEnabled(),
        (int)c.IsPlayPauseToggleEnabled(), (int)c.IsPlaybackPositionEnabled(),
        tl.Position().count() / 10000.0);

    bool wasPlaying = ((int)info.PlaybackStatus() == 4);
    bool okToggle1 = wasPlaying ? apple.TryPauseAsync().get() : apple.TryPlayAsync().get();
    Sleep(400);
    int stAfter1 = (int)apple.GetPlaybackInfo().PlaybackStatus();
    printf("ACTION1 (%s) accepted=%d status_after=%d\n", wasPlaying ? "Pause" : "Play", (int)okToggle1, stAfter1);

    bool okToggle2 = wasPlaying ? apple.TryPlayAsync().get() : apple.TryPauseAsync().get();
    Sleep(400);
    int stAfter2 = (int)apple.GetPlaybackInfo().PlaybackStatus();
    printf("ACTION2 (%s) accepted=%d status_after=%d\n", wasPlaying ? "Play" : "Pause", (int)okToggle2, stAfter2);

    // Seek +3s and verify timeline moves
    int64_t beforeTicks = apple.GetTimelineProperties().Position().count();
    int64_t endTicks = apple.GetTimelineProperties().EndTime().count();
    int64_t targetTicks = beforeTicks + 30000000LL;
    if (endTicks > 10000000LL && targetTicks >= endTicks - 50000000LL) {
        targetTicks = (beforeTicks > 50000000LL) ? (beforeTicks - 50000000LL) : 0;
    }
    bool okSeek = apple.TryChangePlaybackPositionAsync(targetTicks).get();
    Sleep(500);
    int64_t afterTicks = apple.GetTimelineProperties().Position().count();
    printf("SEEK target=%.2fms accepted=%d before=%.2fms after=%.2fms\n",
        targetTicks / 10000.0, (int)okSeek, beforeTicks / 10000.0, afterTicks / 10000.0);
    return 0;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 2) {
        printf("Usage:\n  amsmtcfix-ctl.exe inject <dll_path>\n  amsmtcfix-ctl.exe monitor [seconds]\n  amsmtcfix-ctl.exe test-controls\n  amsmtcfix-ctl.exe stop\n");
        return 2;
    }
    if (_wcsicmp(argv[1], L"inject") == 0) {
        if (argc < 3) {
            printf("Missing dll_path\n");
            return 2;
        }
        return CmdInject(argv[2]);
    }
    if (_wcsicmp(argv[1], L"stop") == 0) {
        return CmdStop();
    }
    if (_wcsicmp(argv[1], L"test-controls") == 0) {
        return CmdTestControls();
    }
    if (_wcsicmp(argv[1], L"monitor") == 0) {
        int secs = (argc >= 3) ? _wtoi(argv[2]) : 8;
        if (secs < 1) secs = 1;
        return CmdMonitor(secs);
    }
    printf("Unknown command.\n");
    return 2;
}
