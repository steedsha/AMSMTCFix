#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <inspectable.h>
#include <objidlbase.h>
#include <SystemMediaTransportControlsInterop.h>
#include <windows.applicationmodel.resources.h>
#include <windows.media.h>

#include "ApplePlayback.h"
#include "SmtcLogic.h"
#include "VtableHook.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <share.h>
#include <string>

namespace {

using namespace ABI::Windows::Media;
using namespace ABI::Windows::Foundation;
using namespace amsmtc::apple;
using namespace amsmtc::logic;

constexpr std::size_t kSlotUpdateTimelineProperties = 12; // ISystemMediaTransportControls2
constexpr std::size_t kSlotDisplayUpdaterUpdate = 17;     // ISystemMediaTransportControlsDisplayUpdater

using UpdateTimelineFn = HRESULT(STDMETHODCALLTYPE*)(
    ISystemMediaTransportControls2*, ISystemMediaTransportControlsTimelineProperties*);
using DisplayUpdaterUpdateFn = HRESULT(STDMETHODCALLTYPE*)(
    ISystemMediaTransportControlsDisplayUpdater*);

using SeekHandlerIface =
    __FITypedEventHandler_2_Windows__CMedia__CSystemMediaTransportControls_Windows__CMedia__CPlaybackPositionChangeRequestedEventArgs;

HMODULE g_hModule = nullptr;
amsmtc::VtableSlotHook g_timelineHook;
amsmtc::VtableSlotHook g_updaterHook;

std::atomic<void*> g_targetSmtc2{ nullptr };
std::atomic<void*> g_targetUpdater{ nullptr };

std::atomic<bool> g_workerStarted{ false };
std::atomic<bool> g_preciseTimelineActive{ false };
std::atomic<bool> g_fixMetadataEnabled{ true };
std::atomic<int> g_activeDetourCalls{ 0 };
std::atomic<uint64_t> g_suppressedNativeTimelines{ 0 };
std::atomic<uint64_t> g_pushedPreciseTimelines{ 0 };
std::atomic<uint64_t> g_fixedMetadataUpdates{ 0 };
std::atomic<uint64_t> g_seekRequests{ 0 };

std::atomic<bool> g_hasPendingSeek{ false };
std::atomic<std::int64_t> g_pendingSeekRaw100ns{ 0 };
std::atomic<std::int64_t> g_offset100ns{ 0 };
std::atomic<bool> g_playerKnownIdle{ false };

std::mutex g_metaMutex;
std::wstring g_cachedInternalArtist;
std::wstring g_cachedInternalAlbum;
std::wstring g_localizedNotPlaying;

std::mutex g_logMutex;
FILE* g_logFile = nullptr;

std::filesystem::path DllDir() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(g_hModule, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    return std::filesystem::path(buf).parent_path();
}

struct FixConfig {
    std::int64_t offsetMs = 0;
    bool enableSeek = true;
    bool fixMetadata = true;
    bool enableLog = false;
};

FixConfig ReadConfig() {
    auto ini = DllDir() / L"amsmtcfix.ini";
    FixConfig cfg{};
    cfg.offsetMs = static_cast<std::int64_t>(
        GetPrivateProfileIntW(L"fix", L"offset_ms", 0, ini.c_str()));
    cfg.enableSeek = (GetPrivateProfileIntW(L"fix", L"enable_seek", 1, ini.c_str()) != 0);
    cfg.fixMetadata = (GetPrivateProfileIntW(L"fix", L"fix_metadata", 1, ini.c_str()) != 0);
    cfg.enableLog = (GetPrivateProfileIntW(L"fix", L"log", 0, ini.c_str()) != 0);
    return cfg;
}

void OpenLog(bool enabled) {
    if (!enabled) return;
    std::lock_guard lock(g_logMutex);
    wchar_t tmp[MAX_PATH]{};
    DWORD n = GetTempPathW(MAX_PATH, tmp);
    if (n == 0 || n >= MAX_PATH) return;
    auto path = std::filesystem::path(tmp) / L"amsmtcfix.log";
    g_logFile = _wfsopen(path.c_str(), L"wb", _SH_DENYNO);
}

void CloseLog() {
    std::lock_guard lock(g_logMutex);
    if (g_logFile) {
        fclose(g_logFile);
        g_logFile = nullptr;
    }
}

void LogLine(const char* fmt, ...) {
    std::lock_guard lock(g_logMutex);
    if (!g_logFile) return;
    fprintf(g_logFile, "[%llu] ", static_cast<unsigned long long>(GetTickCount64()));
    va_list args;
    va_start(args, fmt);
    vfprintf(g_logFile, fmt, args);
    va_end(args);
    fprintf(g_logFile, "\n");
    fflush(g_logFile);
}

std::wstring HStrToWStr(HSTRING hs) {
    if (!hs) return {};
    UINT32 len = 0;
    const wchar_t* raw = WindowsGetStringRawBuffer(hs, &len);
    if (!raw || len == 0) return {};
    return std::wstring(raw, len);
}

std::string WStrToUtf8(std::wstring_view ws) {
    if (ws.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

HSTRING MakeHStr(std::wstring_view ws) {
    HSTRING hs = nullptr;
    WindowsCreateString(ws.data(), static_cast<UINT32>(ws.size()), &hs);
    return hs;
}

/// Loads Apple Music's active localized SMTCPlayer_NotPlaying string directly from its PRI resource map
/// so idle placeholder cleanup works across all Windows / Apple Music display languages without hardcoding.
std::wstring ReadLocalizedNotPlayingString() {
    using namespace ABI::Windows::ApplicationModel::Resources;
    HSTRING cls = MakeHStr(L"Windows.ApplicationModel.Resources.ResourceLoader");
    IResourceLoaderStatics2* statics = nullptr;
    HRESULT hr = RoGetActivationFactory(cls, __uuidof(IResourceLoaderStatics2), reinterpret_cast<void**>(&statics));
    if (cls) WindowsDeleteString(cls);
    if (FAILED(hr) || !statics) return {};

    HSTRING mapName = MakeHStr(L"AMP.UI.Views/Resources");
    IResourceLoader* loader = nullptr;
    hr = statics->GetForViewIndependentUseWithName(mapName, &loader);
    if (mapName) WindowsDeleteString(mapName);
    statics->Release();
    if (FAILED(hr) || !loader) return {};

    HSTRING key = MakeHStr(L"SMTCPlayer_NotPlaying");
    HSTRING val = nullptr;
    hr = loader->GetString(key, &val);
    if (key) WindowsDeleteString(key);
    loader->Release();
    if (FAILED(hr) || !val) return {};

    std::wstring out = HStrToWStr(val);
    WindowsDeleteString(val);
    return out;
}

struct DetourScope {
    DetourScope() noexcept { g_activeDetourCalls.fetch_add(1, std::memory_order_acq_rel); }
    ~DetourScope() noexcept { g_activeDetourCalls.fetch_sub(1, std::memory_order_acq_rel); }
};

/// Agile WinRT TypedEventHandler for SMTC PlaybackPositionChangeRequested.
/// Registering this enables IsPlaybackPositionEnabled=true on Apple Music's native SMTC session.
class SeekRequestedHandler final : public SeekHandlerIface, public IAgileObject {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) noexcept override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(SeekHandlerIface)) {
            *ppv = static_cast<SeekHandlerIface*>(this);
            AddRef();
            return S_OK;
        }
        if (riid == __uuidof(IAgileObject)) {
            *ppv = static_cast<IAgileObject*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() noexcept override {
        return static_cast<ULONG>(refCount_.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() noexcept override {
        ULONG remaining = static_cast<ULONG>(refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1);
        if (remaining == 0) delete this;
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE Invoke(
        ISystemMediaTransportControls*,
        IPlaybackPositionChangeRequestedEventArgs* args) noexcept override
    {
        DetourScope scope;
        if (!args) return S_OK;
        TimeSpan requested{};
        if (SUCCEEDED(args->get_RequestedPlaybackPosition(&requested))) {
            g_pendingSeekRaw100ns.store(requested.Duration, std::memory_order_relaxed);
            g_hasPendingSeek.store(true, std::memory_order_release);
            g_seekRequests.fetch_add(1, std::memory_order_relaxed);
            LogLine("SMTC seek requested: %.2fms", requested.Duration / 10000.0);
        }
        return S_OK;
    }

private:
    std::atomic<LONG> refCount_{ 1 };
};

HRESULT STDMETHODCALLTYPE DetourUpdateTimelineProperties(
    ISystemMediaTransportControls2* self,
    ISystemMediaTransportControlsTimelineProperties* props)
{
    DetourScope scope;
    if (self == g_targetSmtc2.load(std::memory_order_acquire) &&
        g_preciseTimelineActive.load(std::memory_order_acquire))
    {
        g_suppressedNativeTimelines.fetch_add(1, std::memory_order_relaxed);
        return S_OK;
    }
    auto orig = g_timelineHook.Original<UpdateTimelineFn>();
    return orig ? orig(self, props) : S_OK;
}

void SanitizeDisplayUpdater(ISystemMediaTransportControlsDisplayUpdater* updater) {
    if (!updater || !g_fixMetadataEnabled.load(std::memory_order_relaxed)) return;
    IMusicDisplayProperties* music = nullptr;
    if (FAILED(updater->get_MusicProperties(&music)) || !music) return;

    IMusicDisplayProperties2* music2 = nullptr;
    (void)music->QueryInterface(__uuidof(IMusicDisplayProperties2), reinterpret_cast<void**>(&music2));

    HSTRING hTitle = nullptr, hArtist = nullptr, hAlbum = nullptr;
    (void)music->get_Title(&hTitle);
    (void)music->get_Artist(&hArtist);
    if (music2) (void)music2->get_AlbumTitle(&hAlbum);

    std::wstring intArtist, intAlbum, localizedIdle;
    {
        std::lock_guard lock(g_metaMutex);
        intArtist = g_cachedInternalArtist;
        intAlbum = g_cachedInternalAlbum;
        localizedIdle = g_localizedNotPlaying;
    }

    auto norm = NormalizeMetadata(
        HStrToWStr(hTitle), HStrToWStr(hArtist), HStrToWStr(hAlbum),
        intArtist, intAlbum,
        g_playerKnownIdle.load(std::memory_order_acquire),
        localizedIdle);

    if (hTitle) WindowsDeleteString(hTitle);
    if (hArtist) WindowsDeleteString(hArtist);
    if (hAlbum) WindowsDeleteString(hAlbum);

    if (norm.changed) {
        if (norm.isIdlePlaceholder) {
            HSTRING empty = MakeHStr(L"");
            (void)music->put_Title(empty);
            (void)music->put_Artist(empty);
            if (music2) (void)music2->put_AlbumTitle(empty);
            if (empty) WindowsDeleteString(empty);
            LogLine("metadata sanitized: cleared idle placeholder");
        } else {
            HSTRING newArtist = MakeHStr(norm.artist);
            HSTRING newAlbum = MakeHStr(norm.album);
            (void)music->put_Artist(newArtist);
            if (music2) (void)music2->put_AlbumTitle(newAlbum);
            if (newArtist) WindowsDeleteString(newArtist);
            if (newAlbum) WindowsDeleteString(newAlbum);
            g_fixedMetadataUpdates.fetch_add(1, std::memory_order_relaxed);
            LogLine("metadata sanitized: artist=[%s] album=[%s]",
                WStrToUtf8(norm.artist).c_str(), WStrToUtf8(norm.album).c_str());
        }
    }

    if (music2) music2->Release();
    music->Release();
}

HRESULT STDMETHODCALLTYPE DetourDisplayUpdaterUpdate(
    ISystemMediaTransportControlsDisplayUpdater* self)
{
    DetourScope scope;
    if (self == g_targetUpdater.load(std::memory_order_acquire)) {
        SanitizeDisplayUpdater(self);
    }
    auto orig = g_updaterHook.Original<DisplayUpdaterUpdateFn>();
    return orig ? orig(self) : S_OK;
}

HWND FindMainWindowInCurrentProcess() {
    struct Search {
        DWORD pid;
        HWND bestVisible;
        HWND bestWinUI;
    } s{ GetCurrentProcessId(), nullptr, nullptr };

    EnumWindows(+[](HWND hwnd, LPARAM lp) -> BOOL {
        auto* ctx = reinterpret_cast<Search*>(lp);
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != ctx->pid || GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;

        wchar_t cls[128]{};
        GetClassNameW(hwnd, cls, 128);
        const bool isWinUI = (_wcsicmp(cls, L"WinUIDesktopWin32WindowClass") == 0);
        if (isWinUI && IsWindowVisible(hwnd)) {
            ctx->bestWinUI = hwnd;
            return FALSE;
        }
        if (isWinUI && !ctx->bestWinUI) {
            ctx->bestWinUI = hwnd;
        } else if (IsWindowVisible(hwnd) && !ctx->bestVisible) {
            ctx->bestVisible = hwnd;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&s));

    return s.bestWinUI ? s.bestWinUI : s.bestVisible;
}

bool PushTimeline(ISystemMediaTransportControls2* smtc2, const SanitizedTimeline& tl) {
    auto orig = g_timelineHook.Original<UpdateTimelineFn>();
    if (!orig || !smtc2) return false;

    HSTRING cls = MakeHStr(L"Windows.Media.SystemMediaTransportControlsTimelineProperties");
    IInspectable* insp = nullptr;
    HRESULT hr = RoActivateInstance(cls, &insp);
    if (cls) WindowsDeleteString(cls);
    if (FAILED(hr) || !insp) return false;

    ISystemMediaTransportControlsTimelineProperties* props = nullptr;
    hr = insp->QueryInterface(__uuidof(ISystemMediaTransportControlsTimelineProperties),
        reinterpret_cast<void**>(&props));
    insp->Release();
    if (FAILED(hr) || !props) return false;

    TimeSpan zero{ 0 };
    TimeSpan dur{ tl.dur100ns };
    TimeSpan pos{ tl.pos100ns };
    (void)props->put_StartTime(zero);
    (void)props->put_MinSeekTime(zero);
    (void)props->put_EndTime(dur);
    (void)props->put_MaxSeekTime(dur);
    (void)props->put_Position(pos);

    hr = orig(smtc2, props);
    props->Release();
    if (SUCCEEDED(hr)) {
        g_pushedPreciseTimelines.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    return false;
}

struct PlayerHandle {
    IInspectable* raw = nullptr;
    IPlayerV173* v173 = nullptr;
    IPlayerV170* v170 = nullptr;
    IPlayerV164* v164 = nullptr;

    void Release() {
        if (v173) { v173->Release(); v173 = nullptr; }
        if (v170) { v170->Release(); v170 = nullptr; }
        if (v164) { v164->Release(); v164 = nullptr; }
        if (raw) { raw->Release(); raw = nullptr; }
    }

    bool Valid() const { return v173 || v170 || v164; }

    // Calls f(<the IID generation Apple Music answered to>).
    template <typename F>
    HRESULT Visit(F&& f) const {
        if (v173) return f(v173);
        if (v170) return f(v170);
        if (v164) return f(v164);
        return E_NOINTERFACE;
    }

    HRESULT GetNowPlayingItem(IInspectable** out) const {
        return Visit([&](auto* p) { return p->get_NowPlayingItem(reinterpret_cast<void**>(out)); });
    }

    HRESULT GetPlayerState(IInspectable** out) const {
        return Visit([&](auto* p) { return p->get_PlayerState(reinterpret_cast<void**>(out)); });
    }

    HRESULT SetPositionAsync(std::int64_t pos100ns, bool scrubbing) const {
        IInspectable* op = nullptr;
        HRESULT hr = Visit([&](auto* p) {
            return p->SetPositionAsync(pos100ns, scrubbing ? TRUE : FALSE, reinterpret_cast<void**>(&op));
        });
        if (op) op->Release();
        return hr;
    }
};

bool AcquireApplePlayer(PlayerHandle& out) {
    out.Release();
    HMODULE hAmp = GetModuleHandleW(L"AMP.Services.dll");
    if (!hAmp) return false;
    using DllGetActFn = HRESULT(WINAPI*)(HSTRING, IActivationFactory**);
    auto fn = reinterpret_cast<DllGetActFn>(GetProcAddress(hAmp, "DllGetActivationFactory"));
    if (!fn) return false;

    HSTRING cls = MakeHStr(L"AMP.Services.Player");
    IActivationFactory* af = nullptr;
    HRESULT hr = fn(cls, &af);
    if (cls) WindowsDeleteString(cls);
    if (FAILED(hr) || !af) return false;

    IPlayerStatics* statics = nullptr;
    hr = af->QueryInterface(__uuidof(IPlayerStatics), reinterpret_cast<void**>(&statics));
    af->Release();
    if (FAILED(hr) || !statics) return false;

    hr = statics->get_Current(reinterpret_cast<void**>(&out.raw));
    statics->Release();
    if (FAILED(hr) || !out.raw) return false;

    if (FAILED(out.raw->QueryInterface(__uuidof(IPlayerV173), reinterpret_cast<void**>(&out.v173))) &&
        FAILED(out.raw->QueryInterface(__uuidof(IPlayerV170), reinterpret_cast<void**>(&out.v170)))) {
        (void)out.raw->QueryInterface(__uuidof(IPlayerV164), reinterpret_cast<void**>(&out.v164));
    }
    if (!out.Valid()) {
        // Unknown Apple Music build: log once so a new IID generation is easy to spot.
        static bool logged = false;
        if (!logged) {
            logged = true;
            LogLine("AMP.Services.Player exposes no known IPlayer IID; Apple Music was probably updated");
        }
        out.Release();
        return false;
    }
    return true;
}

struct ItemSnapshot {
    TimelineSample sample{};
    bool isPlaceholder = false;
    bool isRadioLiveStream = false;
    bool canBePositioned = true;
    std::wstring artist;
    std::wstring album;
};

template <typename ItemIface>
bool ReadNowPlayingItem(ItemIface* item, ItemSnapshot& out) {
    bool ph = false;
    (void)item->get_IsPlaceholder(&ph);
    out.isPlaceholder = ph;
    if (ph) return true;

    std::int64_t pos = 0, dur = 0;
    std::uint64_t qid = 0;
    HRESULT hrPos = item->get_CurrentPosition(&pos);
    HRESULT hrDur = item->get_Duration(&dur);
    (void)item->get_PlayQueueItemID(&qid);
    if (FAILED(hrPos) || FAILED(hrDur)) return false;

    bool live = false, seekable = true;
    (void)item->get_IsRadioLiveStream(&live);
    (void)item->get_CanBePositioned(&seekable);

    out.sample.pos100ns = pos;
    out.sample.dur100ns = dur;
    out.sample.queueItemId = qid;
    out.isRadioLiveStream = live;
    out.canBePositioned = seekable;

    HSTRING hArtist = nullptr, hAlbum = nullptr;
    (void)item->get_Artist(&hArtist);
    (void)item->get_Album(&hAlbum);
    out.artist = HStrToWStr(hArtist);
    out.album = HStrToWStr(hAlbum);
    if (hArtist) WindowsDeleteString(hArtist);
    if (hAlbum) WindowsDeleteString(hAlbum);
    return true;
}

template <typename ItemIface>
bool TryReadItem(IInspectable* insp, ItemSnapshot& out) {
    ItemIface* item = nullptr;
    if (FAILED(insp->QueryInterface(__uuidof(ItemIface), reinterpret_cast<void**>(&item))) || !item) return false;
    const bool ok = ReadNowPlayingItem(item, out);
    item->Release();
    return ok;
}

bool ReadItemAnyVersion(IInspectable* insp, ItemSnapshot& out) {
    // An object answers to exactly one generation's IID, so the other QIs fail harmlessly.
    return TryReadItem<INowPlayingItemV173>(insp, out) || TryReadItem<INowPlayingItemV170>(insp, out) ||
           TryReadItem<INowPlayingItemV164>(insp, out);
}

void SyncPlaybackStatusAndControls(
    ISystemMediaTransportControls* smtc,
    bool isPlaying,
    bool isPaused,
    bool hasTrack,
    bool canPlay,
    bool canPause)
{
    if (!smtc) return;

    MediaPlaybackStatus desired = MediaPlaybackStatus_Stopped;
    if (isPlaying) {
        desired = MediaPlaybackStatus_Playing;
    } else if (isPaused || hasTrack) {
        desired = MediaPlaybackStatus_Paused;
    }
    MediaPlaybackStatus current = MediaPlaybackStatus_Closed;
    if (SUCCEEDED(smtc->get_PlaybackStatus(&current)) && current != desired) {
        (void)smtc->put_PlaybackStatus(desired);
    }

    if (hasTrack && (canPlay || canPause || isPlaying || isPaused)) {
        boolean playEn = FALSE, pauseEn = FALSE;
        if (SUCCEEDED(smtc->get_IsPlayEnabled(&playEn)) && !playEn) {
            (void)smtc->put_IsPlayEnabled(TRUE);
        }
        if (SUCCEEDED(smtc->get_IsPauseEnabled(&pauseEn)) && !pauseEn) {
            (void)smtc->put_IsPauseEnabled(TRUE);
        }
    }
}

DWORD WINAPI WorkerThread(LPVOID) {
    const FixConfig cfg = ReadConfig();
    OpenLog(cfg.enableLog);
    LogLine("AMSMTCFix worker started pid=%lu", GetCurrentProcessId());

    HANDLE hStop = CreateEventW(nullptr, TRUE, FALSE, L"Local\\AMSMTCFix_Stop");
    if (hStop) ResetEvent(hStop);
    HANDLE hActive = CreateEventW(nullptr, TRUE, FALSE, L"Local\\AMSMTCFix_Active");

    HRESULT hrRo = RoInitialize(RO_INIT_MULTITHREADED);
    LogLine("RoInitialize hr=0x%08X", static_cast<unsigned>(hrRo));

    {
        std::wstring localizedIdle = ReadLocalizedNotPlayingString();
        if (!localizedIdle.empty()) {
            LogLine("Loaded localized SMTCPlayer_NotPlaying=[%s]", WStrToUtf8(localizedIdle).c_str());
            std::lock_guard lock(g_metaMutex);
            g_localizedNotPlaying = std::move(localizedIdle);
        }
    }

    HWND mainHwnd = nullptr;
    while (!mainHwnd && (!hStop || WaitForSingleObject(hStop, 0) != WAIT_OBJECT_0)) {
        mainHwnd = FindMainWindowInCurrentProcess();
        if (!mainHwnd) Sleep(100);
    }

    ISystemMediaTransportControls* smtc = nullptr;
    ISystemMediaTransportControls2* smtc2 = nullptr;
    ISystemMediaTransportControlsDisplayUpdater* updater = nullptr;

    if (mainHwnd) {
        HSTRING cls = MakeHStr(L"Windows.Media.SystemMediaTransportControls");
        ISystemMediaTransportControlsInterop* interop = nullptr;
        HRESULT hr = RoGetActivationFactory(
            cls, __uuidof(ISystemMediaTransportControlsInterop), reinterpret_cast<void**>(&interop));
        if (cls) WindowsDeleteString(cls);
        if (SUCCEEDED(hr) && interop) {
            hr = interop->GetForWindow(
                mainHwnd, __uuidof(ISystemMediaTransportControls), reinterpret_cast<void**>(&smtc));
            interop->Release();
            LogLine("GetForWindow hwnd=%p hr=0x%08X smtc=%p",
                static_cast<void*>(mainHwnd), static_cast<unsigned>(hr), static_cast<void*>(smtc));
        } else {
            LogLine("RoGetActivationFactory(SMTCInterop) failed hr=0x%08X", static_cast<unsigned>(hr));
        }
    }

    if (smtc) {
        (void)smtc->QueryInterface(__uuidof(ISystemMediaTransportControls2), reinterpret_cast<void**>(&smtc2));
        (void)smtc->get_DisplayUpdater(&updater);
    }

    g_targetSmtc2.store(smtc2, std::memory_order_release);
    g_targetUpdater.store(updater, std::memory_order_release);
    g_fixMetadataEnabled.store(cfg.fixMetadata, std::memory_order_relaxed);
    g_offset100ns.store(cfg.offsetMs * TimelineTracker::kTicksPerMs, std::memory_order_relaxed);

    bool tlHooked = smtc2 && g_timelineHook.Install(
        smtc2, kSlotUpdateTimelineProperties, reinterpret_cast<void*>(&DetourUpdateTimelineProperties));
    bool upHooked = updater && g_updaterHook.Install(
        updater, kSlotDisplayUpdaterUpdate, reinterpret_cast<void*>(&DetourDisplayUpdaterUpdate));

    EventRegistrationToken seekToken{};
    bool seekRegistered = false;
    if (smtc2 && cfg.enableSeek) {
        auto* seekHandler = new SeekRequestedHandler();
        HRESULT hrSeek = smtc2->add_PlaybackPositionChangeRequested(seekHandler, &seekToken);
        seekHandler->Release();
        seekRegistered = SUCCEEDED(hrSeek);
        LogLine("PlaybackPositionChangeRequested registered=%d hr=0x%08X",
            static_cast<int>(seekRegistered), static_cast<unsigned>(hrSeek));
    }

    LogLine("Hooks installed: timeline=%d updater=%d seek=%d",
        static_cast<int>(tlHooked), static_cast<int>(upHooked), static_cast<int>(seekRegistered));

    if (tlHooked || upHooked) {
        if (hActive) SetEvent(hActive);
    }

    if (updater && upHooked && cfg.fixMetadata) {
        SanitizeDisplayUpdater(updater);
        if (auto origUp = g_updaterHook.Original<DisplayUpdaterUpdateFn>()) {
            (void)origUp(updater);
        }
    }

    PlayerHandle player{};
    TimelineTracker tracker(cfg.offsetMs);
    LogLine("Config: offset_ms=%lld enable_seek=%d fix_metadata=%d log=%d",
        static_cast<long long>(cfg.offsetMs),
        static_cast<int>(cfg.enableSeek),
        static_cast<int>(cfg.fixMetadata),
        static_cast<int>(cfg.enableLog));

    int playerRetryCounter = 0;
    while (!hStop || WaitForSingleObject(hStop, 20) == WAIT_TIMEOUT) {
        if (!player.Valid()) {
            if (playerRetryCounter++ % 25 == 0) {
                if (AcquireApplePlayer(player)) {
                    LogLine("Acquired AMP.Services.Player (v173=%d v170=%d v164=%d)",
                        static_cast<int>(player.v173 != nullptr),
                        static_cast<int>(player.v170 != nullptr),
                        static_cast<int>(player.v164 != nullptr));
                }
            }
            continue;
        }

        bool isPlaying = false, isPaused = false, canPlay = false, canPause = false;
        IInspectable* stateInsp = nullptr;
        if (SUCCEEDED(player.GetPlayerState(&stateInsp)) && stateInsp) {
            IPlayerState* ps = nullptr;
            if (SUCCEEDED(stateInsp->QueryInterface(__uuidof(IPlayerState), reinterpret_cast<void**>(&ps))) && ps) {
                (void)ps->get_IsPlaying(&isPlaying);
                (void)ps->get_IsPaused(&isPaused);
                (void)ps->get_CanPlay(&canPlay);
                (void)ps->get_CanPause(&canPause);
                ps->Release();
            }
            stateInsp->Release();
        }

        IInspectable* itemInsp = nullptr;
        if (SUCCEEDED(player.GetNowPlayingItem(&itemInsp)) && itemInsp) {
            ItemSnapshot snap{};
            snap.sample.playing = isPlaying;
            bool readOk = false;

            readOk = ReadItemAnyVersion(itemInsp, snap);
            itemInsp->Release();

            if (readOk && !snap.isPlaceholder) {
                // Validate and apply queued SMTC seek request against item capability & duration.
                if (g_hasPendingSeek.exchange(false, std::memory_order_acq_rel)) {
                    const auto target = SanitizeSeekTarget(
                        g_pendingSeekRaw100ns.load(std::memory_order_relaxed),
                        g_offset100ns.load(std::memory_order_relaxed),
                        snap.sample.dur100ns,
                        snap.canBePositioned,
                        snap.isRadioLiveStream);
                    if (target.has_value()) {
                        HRESULT hrSet = player.SetPositionAsync(*target, false);
                        LogLine("Player::SetPositionAsync(%.2fms) hr=0x%08X",
                            *target / 10000.0, static_cast<unsigned>(hrSet));
                    } else {
                        LogLine("SMTC seek ignored (seekable=%d live=%d dur=%.2fms)",
                            static_cast<int>(snap.canBePositioned),
                            static_cast<int>(snap.isRadioLiveStream),
                            snap.sample.dur100ns / 10000.0);
                    }
                }

                SyncPlaybackStatusAndControls(smtc, isPlaying, isPaused, true, canPlay, canPause);
                g_playerKnownIdle.store(false, std::memory_order_release);
                {
                    std::lock_guard lock(g_metaMutex);
                    g_cachedInternalArtist = std::move(snap.artist);
                    g_cachedInternalAlbum = std::move(snap.album);
                }
                g_preciseTimelineActive.store(true, std::memory_order_release);
                if (auto out = tracker.OnSample(snap.sample)) {
                    if (smtc2 && tlHooked) {
                        (void)PushTimeline(smtc2, *out);
                    }
                }
            } else {
                g_hasPendingSeek.store(false, std::memory_order_relaxed);
                g_playerKnownIdle.store(true, std::memory_order_release);
                SyncPlaybackStatusAndControls(smtc, false, false, false, false, false);
                g_preciseTimelineActive.store(false, std::memory_order_release);
                tracker.Reset();
            }
        } else {
            g_hasPendingSeek.store(false, std::memory_order_relaxed);
            g_playerKnownIdle.store(true, std::memory_order_release);
            SyncPlaybackStatusAndControls(smtc, isPlaying, isPaused, false, canPlay, canPause);
            g_preciseTimelineActive.store(false, std::memory_order_release);
            tracker.Reset();
        }
    }

    LogLine("Stopping: pushed=%llu suppressed=%llu metaFixed=%llu seeks=%llu",
        static_cast<unsigned long long>(g_pushedPreciseTimelines.load()),
        static_cast<unsigned long long>(g_suppressedNativeTimelines.load()),
        static_cast<unsigned long long>(g_fixedMetadataUpdates.load()),
        static_cast<unsigned long long>(g_seekRequests.load()));

    g_preciseTimelineActive.store(false, std::memory_order_release);
    if (smtc2 && seekRegistered) {
        (void)smtc2->remove_PlaybackPositionChangeRequested(seekToken);
    }
    g_timelineHook.Uninstall();
    g_updaterHook.Uninstall();
    g_targetSmtc2.store(nullptr, std::memory_order_release);
    g_targetUpdater.store(nullptr, std::memory_order_release);

    // Grace period for any thread that fetched a vtable pointer or queued a WinRT callback
    // right before hook removal, then wait until all active detour scopes exit.
    Sleep(150);
    for (int i = 0; i < 100 && g_activeDetourCalls.load(std::memory_order_acquire) > 0; ++i) {
        Sleep(10);
    }

    player.Release();
    if (updater) updater->Release();
    if (smtc2) smtc2->Release();
    if (smtc) smtc->Release();

    if (SUCCEEDED(hrRo)) RoUninitialize();
    if (hActive) { ResetEvent(hActive); CloseHandle(hActive); }
    if (hStop) CloseHandle(hStop);

    LogLine("AMSMTCFix cleanly unloaded");
    CloseLog();
    FreeLibraryAndExitThread(g_hModule, 0);
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hModule = hModule;
        DisableThreadLibraryCalls(hModule);
        if (!g_workerStarted.exchange(true, std::memory_order_acq_rel)) {
            HANDLE th = CreateThread(nullptr, 0, WorkerThread, nullptr, 0, nullptr);
            if (th) CloseHandle(th);
        }
    }
    return TRUE;
}
