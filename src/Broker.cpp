#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <appmodel.h>
#include <tlhelp32.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <share.h>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kApplePackageFamilyName[] = L"AppleInc.AppleMusicWin_nzyj5cx40ttqa";
constexpr wchar_t kTargetExe[] = L"AppleMusic.exe";
constexpr wchar_t kDllName[] = L"amsmtcfix.dll";

std::filesystem::path BrokerDir() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    return std::filesystem::path(buf).parent_path();
}

FILE* g_log = nullptr;

void OpenLog() {
    auto ini = BrokerDir() / L"amsmtcfix.ini";
    if (GetPrivateProfileIntW(L"fix", L"log", 0, ini.c_str()) == 0) return;
    auto p = BrokerDir() / L"broker.log";
    g_log = _wfsopen(p.c_str(), L"wb", _SH_DENYNO);
}

void CloseLog() {
    if (g_log) {
        fclose(g_log);
        g_log = nullptr;
    }
}

void Log(const char* fmt, ...) {
    if (!g_log) return;
    fprintf(g_log, "[%llu] ", static_cast<unsigned long long>(GetTickCount64()));
    va_list args;
    va_start(args, fmt);
    vfprintf(g_log, fmt, args);
    va_end(args);
    fprintf(g_log, "\n");
    fflush(g_log);
}

bool SameFileIdentity(const std::filesystem::path& a, const std::filesystem::path& b) {
    constexpr DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    HANDLE fa = CreateFileW(a.c_str(), FILE_READ_ATTRIBUTES, share, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (fa == INVALID_HANDLE_VALUE) return false;
    HANDLE fb = CreateFileW(b.c_str(), FILE_READ_ATTRIBUTES, share, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    BY_HANDLE_FILE_INFORMATION ia{}, ib{};
    const bool same = fb != INVALID_HANDLE_VALUE &&
        GetFileInformationByHandle(fa, &ia) &&
        GetFileInformationByHandle(fb, &ib) &&
        ia.dwVolumeSerialNumber == ib.dwVolumeSerialNumber &&
        ia.nFileIndexHigh == ib.nFileIndexHigh &&
        ia.nFileIndexLow == ib.nFileIndexLow;
    CloseHandle(fa);
    if (fb != INVALID_HANDLE_VALUE) CloseHandle(fb);
    return same;
}

std::filesystem::path ProcessImagePath(HANDLE proc) {
    std::wstring buf(32768, L'\0');
    DWORD chars = static_cast<DWORD>(buf.size());
    if (!QueryFullProcessImageNameW(proc, 0, buf.data(), &chars)) return {};
    buf.resize(chars);
    return buf;
}

bool IsInstalledAppleMusicProcess(HANDLE proc) {
    const auto image = ProcessImagePath(proc);
    if (image.empty() || _wcsicmp(image.filename().c_str(), kTargetExe) != 0) return false;

    UINT32 count = 0, chars = 0;
    if (GetPackagesByPackageFamily(kApplePackageFamilyName, &count, nullptr, &chars, nullptr) != ERROR_INSUFFICIENT_BUFFER ||
        count == 0 || count > 128 || chars > 65536) {
        return false;
    }
    std::vector<PWSTR> names(count);
    std::vector<wchar_t> buffer(chars);
    if (GetPackagesByPackageFamily(kApplePackageFamilyName, &count, names.data(), &chars, buffer.data()) != ERROR_SUCCESS) {
        return false;
    }
    for (UINT32 i = 0; i < count; ++i) {
        UINT32 pathChars = 0;
        if (GetPackagePathByFullName(names[i], &pathChars, nullptr) != ERROR_INSUFFICIENT_BUFFER ||
            pathChars == 0 || pathChars > 32768) {
            continue;
        }
        std::wstring pkgDir(pathChars, L'\0');
        if (GetPackagePathByFullName(names[i], &pathChars, pkgDir.data()) != ERROR_SUCCESS) continue;
        pkgDir.resize(pathChars - 1);
        std::filesystem::path expectedDir(pkgDir);
        if (SameFileIdentity(image.parent_path(), expectedDir) &&
            SameFileIdentity(image, expectedDir / kTargetExe)) {
            return true;
        }
    }
    return false;
}

ULONGLONG ProcessCreationTime(HANDLE proc) {
    FILETIME c{}, e{}, k{}, u{};
    if (!GetProcessTimes(proc, &c, &e, &k, &u)) return 0;
    ULARGE_INTEGER v{};
    v.LowPart = c.dwLowDateTime;
    v.HighPart = c.dwHighDateTime;
    return v.QuadPart;
}

std::vector<DWORD> FindSessionAppleMusicPids() {
    std::vector<DWORD> pids;
    DWORD ownSession = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &ownSession)) return pids;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return pids;
    PROCESSENTRY32W pe{ sizeof(pe) };
    if (Process32FirstW(snap, &pe)) {
        do {
            DWORD s = 0;
            if (_wcsicmp(pe.szExeFile, kTargetExe) == 0 &&
                ProcessIdToSessionId(pe.th32ProcessID, &s) && s == ownSession) {
                pids.push_back(pe.th32ProcessID);
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pids;
}

bool IsModuleLoaded(DWORD pid, const wchar_t* moduleName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W me{ sizeof(me) };
    bool found = false;
    if (Module32FirstW(snap, &me)) {
        do {
            if (_wcsicmp(me.szModule, moduleName) == 0) {
                found = true;
                break;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return found;
}

bool InjectDll(DWORD pid, const std::filesystem::path& dllPath) {
    constexpr DWORD access = PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                             PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ;
    HANDLE proc = OpenProcess(access, FALSE, pid);
    if (!proc) {
        Log("OpenProcess(%lu) failed err=%lu", pid, GetLastError());
        return false;
    }
    if (!IsInstalledAppleMusicProcess(proc)) {
        Log("PID %lu failed MSIX package verification", pid);
        CloseHandle(proc);
        return false;
    }

    const std::wstring wpath = dllPath.wstring();
    const SIZE_T bytes = (wpath.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote || !WriteProcessMemory(proc, remote, wpath.c_str(), bytes, nullptr)) {
        Log("Alloc/Write failed err=%lu", GetLastError());
        if (remote) VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return false;
    }

    auto loadLib = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
    HANDLE th = CreateRemoteThread(proc, nullptr, 0, loadLib, remote, 0, nullptr);
    if (!th) {
        Log("CreateRemoteThread failed err=%lu", GetLastError());
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        CloseHandle(proc);
        return false;
    }

    DWORD wait = WaitForSingleObject(th, 15000);
    DWORD exitCode = 0;
    if (wait == WAIT_OBJECT_0) GetExitCodeThread(th, &exitCode);
    CloseHandle(th);
    if (wait == WAIT_OBJECT_0) VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
    CloseHandle(proc);

    Log("Inject pid=%lu wait=%lu modLow32=0x%08lX", pid, wait, exitCode);
    return wait == WAIT_OBJECT_0 && exitCode != 0;
}

} // namespace

int wmain() {
    OpenLog();
    Log("AMSMTCFix broker started pid=%lu", GetCurrentProcessId());

    const auto dllPath = BrokerDir() / kDllName;
    if (!std::filesystem::exists(dllPath)) {
        Log("Missing DLL next to broker");
        CloseLog();
        return 1;
    }

    HANDLE hStop = CreateEventW(nullptr, TRUE, FALSE, L"Local\\AMSMTCFix_Stop");
    if (hStop) ResetEvent(hStop);

    // Wait up to 15s for the newest valid AppleMusic.exe in this session.
    DWORD boundPid = 0;
    HANDLE boundHandle = nullptr;
    for (int attempt = 0; attempt < 150 && !boundHandle; ++attempt) {
        if (hStop && WaitForSingleObject(hStop, 0) == WAIT_OBJECT_0) break;

        ULONGLONG bestTime = 0;
        for (DWORD pid : FindSessionAppleMusicPids()) {
            HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (!h) continue;
            if (IsInstalledAppleMusicProcess(h)) {
                ULONGLONG t = ProcessCreationTime(h);
                if (!boundHandle || t >= bestTime) {
                    if (boundHandle) CloseHandle(boundHandle);
                    boundHandle = h;
                    boundPid = pid;
                    bestTime = t;
                    continue;
                }
            }
            CloseHandle(h);
        }
        if (!boundHandle) Sleep(100);
    }

    if (!boundHandle) {
        Log("No AppleMusic.exe appeared within startup grace; exiting");
        if (hStop) CloseHandle(hStop);
        CloseLog();
        return 0;
    }

    Log("Bound to AppleMusic.exe pid=%lu", boundPid);

    if (IsModuleLoaded(boundPid, kDllName)) {
        Log("amsmtcfix.dll already loaded in pid=%lu", boundPid);
    } else {
        // Retry briefly in case AppleMusic.exe is still initializing its loader/WinUI.
        bool injected = false;
        for (int i = 0; i < 10 && !injected; ++i) {
            if (WaitForSingleObject(boundHandle, 0) == WAIT_OBJECT_0) break;
            if (hStop && WaitForSingleObject(hStop, 0) == WAIT_OBJECT_0) break;
            injected = InjectDll(boundPid, dllPath);
            if (!injected) Sleep(300);
        }
        if (!injected) {
            Log("Failed to inject into pid=%lu; exiting", boundPid);
            CloseHandle(boundHandle);
            if (hStop) CloseHandle(hStop);
            CloseLog();
            return 2;
        }
    }

    // Idle at 0% CPU until AppleMusic.exe exits or stop is requested.
    if (hStop) {
        HANDLE handles[2] = { boundHandle, hStop };
        DWORD w = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        Log("Exiting (wait=%lu: %s)", w, (w == WAIT_OBJECT_0) ? "AppleMusic exited" : "Stop signaled");
    } else {
        WaitForSingleObject(boundHandle, INFINITE);
        Log("Exiting (AppleMusic exited)");
    }

    CloseHandle(boundHandle);
    if (hStop) CloseHandle(hStop);
    CloseLog();
    return 0;
}
