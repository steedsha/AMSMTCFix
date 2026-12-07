#pragma once

#include <cstdint>
#include <inspectable.h>
#include <winstring.h>

// Read-only + transport control ABI prefix for Apple Music's in-process AMP.Services.Player.
// Loaded via AMP.Services.dll!DllGetActivationFactory (no WinMD projection required).
// Supports both 1.6.4.x (Legacy) and 1.7.0.x (Modern) IID generations.
namespace amsmtc::apple {

struct __declspec(uuid("34D100F9-0F0A-5980-8F04-7AF57FDB29B0")) IPlayerStatics : ::IInspectable {
    virtual HRESULT __stdcall get_Current(void**) noexcept = 0;
};

#define AMSMTC_IPLAYER_METHODS                                                                  \
    virtual HRESULT __stdcall get_NowPlayingItem(void**) noexcept = 0;                          \
    virtual HRESULT __stdcall get_PlayerState(void**) noexcept = 0;                             \
    virtual HRESULT __stdcall StartOrQueueLibraryPlaybackAsync(void*, void**) noexcept = 0;     \
    virtual HRESULT __stdcall StartVUIPlaybackAsync(void*, void**) noexcept = 0;                \
    virtual HRESULT __stdcall CreateAndPlayStationAsync(void*, HSTRING, void**) noexcept = 0;   \
    virtual HRESULT __stdcall EnsureObjectGraphAsync(void**) noexcept = 0;                      \
    virtual HRESULT __stdcall PlayAsync(void**) noexcept = 0;                                   \
    virtual HRESULT __stdcall PauseAsync(void**) noexcept = 0;                                  \
    virtual HRESULT __stdcall StopAsync(void**) noexcept = 0;                                   \
    virtual HRESULT __stdcall GoBackAsync(void**) noexcept = 0;                                 \
    virtual HRESULT __stdcall SkipPreviousAsync(void**) noexcept = 0;                           \
    virtual HRESULT __stdcall SkipNextAsync(void**) noexcept = 0;                               \
    virtual HRESULT __stdcall ClearAsync(void**) noexcept = 0;                                  \
    virtual HRESULT __stdcall SetShuffleModeAsync(std::int32_t, void**) noexcept = 0;           \
    virtual HRESULT __stdcall SetRepeatModeAsync(std::int32_t, void**) noexcept = 0;            \
    virtual HRESULT __stdcall SetTargetPlayRateAsync(double, void**) noexcept = 0;              \
    virtual HRESULT __stdcall SetPositionAsync(std::int64_t, boolean, void**) noexcept = 0;     \
    virtual HRESULT __stdcall SetPositionWithConfirmationAsync(std::int64_t, void**) noexcept = 0; \
    virtual HRESULT __stdcall SetPositionAsync2(std::int64_t, boolean, boolean, void**) noexcept = 0; \
    virtual HRESULT __stdcall SetPositionAsync3(std::int64_t, boolean, std::uint32_t, void**) noexcept = 0; \
    virtual HRESULT __stdcall SetPositionWithConfirmationAsync2(std::int64_t, std::uint32_t, void**) noexcept = 0; \
    virtual HRESULT __stdcall SetVolumeAsync(double, void**) noexcept = 0;                      \
    virtual HRESULT __stdcall SetMuteAsync(boolean, void**) noexcept = 0;

struct __declspec(uuid("F807B158-B2E7-5CF7-A512-8B0BE767DF1B")) IPlayerV170 : ::IInspectable {
    AMSMTC_IPLAYER_METHODS
};

struct __declspec(uuid("958DA6F6-2E93-5BA7-B604-28DD57FEB8E0")) IPlayerV164 : ::IInspectable {
    AMSMTC_IPLAYER_METHODS
};

#undef AMSMTC_IPLAYER_METHODS

struct __declspec(uuid("BEFB99EB-336F-5199-9FB2-63635BC47319")) IPlayerState : ::IInspectable {
    virtual HRESULT __stdcall get_CanPlay(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_CanPause(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_CanStop(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_CanRewind(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_CanFF(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_CanGoBack(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_CanSkipPrevious(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_CanSkipNext(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_PreferMusicControls(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_CanShuffle(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_ShuffleMode(std::int32_t*) noexcept = 0;
    virtual HRESULT __stdcall get_CanRepeat(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_RepeatMode(std::int32_t*) noexcept = 0;
    virtual HRESULT __stdcall get_TargetPlayRate(double*) noexcept = 0;
    virtual HRESULT __stdcall get_CanSetVolume(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_Volume(double*) noexcept = 0;
    virtual HRESULT __stdcall get_CanMute(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_IsMuted(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_IsPaused(bool*) noexcept = 0;
    virtual HRESULT __stdcall get_IsPlaying(bool*) noexcept = 0;
};

#define AMSMTC_INOWPLAYING_METHODS                                                              \
    virtual HRESULT __stdcall get_Subtitle(HSTRING*) noexcept = 0;                              \
    virtual HRESULT __stdcall get_Artist(HSTRING*) noexcept = 0;                                \
    virtual HRESULT __stdcall get_Album(HSTRING*) noexcept = 0;                                 \
    virtual HRESULT __stdcall get_TrackNumber(std::int32_t*) noexcept = 0;                      \
    virtual HRESULT __stdcall get_TrackCount(std::int32_t*) noexcept = 0;                       \
    virtual HRESULT __stdcall get_Artwork(void**) noexcept = 0;                                 \
    virtual HRESULT __stdcall get_PlaybackMediaType(std::int32_t*) noexcept = 0;                \
    virtual HRESULT __stdcall get_ExplicitState(std::int32_t*) noexcept = 0;                    \
    virtual HRESULT __stdcall get_VideoRatingString(HSTRING*) noexcept = 0;                     \
    virtual HRESULT __stdcall get_RottonTomatoRating(void**) noexcept = 0;                      \
    virtual HRESULT __stdcall get_RottonTomatoScore(void**) noexcept = 0;                       \
    virtual HRESULT __stdcall get_CommonSenseRating(void**) noexcept = 0;                       \
    virtual HRESULT __stdcall get_ISOReleaseDate(HSTRING*) noexcept = 0;                        \
    virtual HRESULT __stdcall get_Name(HSTRING*) noexcept = 0;                                  \
    virtual HRESULT __stdcall get_TVShowName(HSTRING*) noexcept = 0;                            \
    virtual HRESULT __stdcall get_Genre(HSTRING*) noexcept = 0;                                 \
    virtual HRESULT __stdcall get_Description(HSTRING*) noexcept = 0;                           \
    virtual HRESULT __stdcall get_Accessibility(void**) noexcept = 0;                           \
    virtual HRESULT __stdcall get_IsPlaceholder(bool*) noexcept = 0;                            \
    virtual HRESULT __stdcall get_IsRadio(bool*) noexcept = 0;                                  \
    virtual HRESULT __stdcall get_IsRadioLiveStream(bool*) noexcept = 0;                        \
    virtual HRESULT __stdcall get_Reactions(void**) noexcept = 0;                               \
    virtual HRESULT __stdcall get_ShowCanonicalId(HSTRING*) noexcept = 0;                       \
    virtual HRESULT __stdcall get_ScrubberMode(std::int32_t*) noexcept = 0;                     \
    virtual HRESULT __stdcall get_CurrentPosition(std::int64_t*) noexcept = 0;                  \
    virtual HRESULT __stdcall get_Duration(std::int64_t*) noexcept = 0;                         \
    virtual HRESULT __stdcall get_LoadTimeIsValid(bool*) noexcept = 0;                          \
    virtual HRESULT __stdcall get_LoadTime(std::int64_t*) noexcept = 0;                         \
    virtual HRESULT __stdcall get_MinLoadTime(std::int64_t*) noexcept = 0;                      \
    virtual HRESULT __stdcall get_CanBePositioned(bool*) noexcept = 0;                          \
    virtual HRESULT __stdcall get_LiveMode(std::int32_t*) noexcept = 0;                         \
    virtual HRESULT __stdcall get_CurrentDate(std::uint64_t*) noexcept = 0;                     \
    virtual HRESULT __stdcall get_AudioFormat(std::int32_t*) noexcept = 0;                      \
    virtual HRESULT __stdcall get_AudioFormatSampleRate(void**) noexcept = 0;                   \
    virtual HRESULT __stdcall get_AudioFormatBitDepth(void**) noexcept = 0;                     \
    virtual HRESULT __stdcall get_HLSMetadata(void**) noexcept = 0;                             \
    virtual HRESULT __stdcall get_HasVideo(bool*) noexcept = 0;                                 \
    virtual HRESULT __stdcall get_VideoPresentationSize(void*) noexcept = 0;                    \
    virtual HRESULT __stdcall get_VideoColorCapability(std::int32_t*) noexcept = 0;             \
    virtual HRESULT __stdcall get_PlayQueueItemID(std::uint64_t*) noexcept = 0;

struct __declspec(uuid("2DC5F65C-28F6-58AA-87CF-E4A7DF9B9A4B")) INowPlayingItemV170 : ::IInspectable {
    AMSMTC_INOWPLAYING_METHODS
};

struct __declspec(uuid("E376ACB7-0569-56C5-8443-A288ACD362EA")) INowPlayingItemV164 : ::IInspectable {
    AMSMTC_INOWPLAYING_METHODS
};

#undef AMSMTC_INOWPLAYING_METHODS

} // namespace amsmtc::apple
