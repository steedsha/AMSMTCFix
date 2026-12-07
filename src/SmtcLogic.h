#pragma once

#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <optional>
#include <string>
#include <string_view>

namespace amsmtc::logic {

inline std::wstring Trim(std::wstring_view s) {
    size_t start = 0;
    while (start < s.size() && std::iswspace(s[start])) ++start;
    size_t end = s.size();
    while (end > start && std::iswspace(s[end - 1])) --end;
    return std::wstring(s.substr(start, end - start));
}

inline std::wstring ToLowerAscii(std::wstring_view s) {
    std::wstring out(s);
    for (wchar_t& c : out) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return out;
}

/// Returns true for Apple Music's localized SMTCPlayer_NotPlaying placeholder titles.
inline bool IsIdlePlaceholderTitle(std::wstring_view title) {
    const std::wstring trimmed = Trim(title);
    if (trimmed.empty()) return true;
    if (trimmed == L"\u672a\u5728\u64ad\u653e" ||     // 未在播放
        trimmed == L"\u672a\u64ad\u653e" ||           // 未播放
        trimmed == L"\u6682\u65e0\u64ad\u653e" ||     // 暂无播放
        trimmed == L"\u505c\u6b62\u64ad\u653e" ||     // 停止播放
        trimmed == L"\u518d\u751f\u505c\u6b62\u4e2d") // 再生停止中
    {
        return true;
    }
    const std::wstring lower = ToLowerAscii(trimmed);
    return lower == L"not playing" ||
           lower == L"nothing playing" ||
           lower == L"nothing is playing" ||
           lower == L"no media playing" ||
           lower == L"no song playing";
}

struct NormalizedMetadata {
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    bool isIdlePlaceholder = false;
    bool changed = false;
};

/// Apple Music puts "Artist — Album" (U+2014 em dash) into SMTC Artist and leaves AlbumTitle empty.
/// Split it cleanly when AlbumTitle is empty; prefer explicit internal artist/album if supplied.
inline NormalizedMetadata NormalizeMetadata(
    std::wstring_view smtcTitle,
    std::wstring_view smtcArtist,
    std::wstring_view smtcAlbum,
    std::wstring_view internalArtist = L"",
    std::wstring_view internalAlbum = L"")
{
    NormalizedMetadata out;
    out.title = std::wstring(smtcTitle);
    out.artist = std::wstring(smtcArtist);
    out.album = std::wstring(smtcAlbum);

    if (IsIdlePlaceholderTitle(smtcTitle) && Trim(smtcArtist).empty() && Trim(smtcAlbum).empty()) {
        out.isIdlePlaceholder = true;
        if (!out.title.empty()) {
            out.title.clear();
            out.changed = true;
        }
        return out;
    }

    const std::wstring intArtist = Trim(internalArtist);
    const std::wstring intAlbum = Trim(internalAlbum);
    if (!intArtist.empty() && !intAlbum.empty()) {
        if (out.artist != intArtist || out.album != intAlbum) {
            out.artist = intArtist;
            out.album = intAlbum;
            out.changed = true;
        }
        return out;
    }

    if (Trim(out.album).empty()) {
        // Primary separator used by Apple Music Windows: " — " (space + U+2014 + space)
        constexpr std::wstring_view kEmDashSep = L" \u2014 ";
        const size_t pos = out.artist.find(kEmDashSep);
        if (pos != std::wstring::npos) {
            const std::wstring left = Trim(std::wstring_view(out.artist).substr(0, pos));
            const std::wstring right = Trim(std::wstring_view(out.artist).substr(pos + kEmDashSep.size()));
            if (!left.empty() && !right.empty()) {
                out.artist = left;
                out.album = right;
                out.changed = true;
            }
        }
    }

    return out;
}

struct TimelineSample {
    std::int64_t pos100ns = 0;
    std::int64_t dur100ns = 0;
    std::uint64_t queueItemId = 0;
    bool playing = false;
};

struct SanitizedTimeline {
    std::int64_t pos100ns = 0;
    std::int64_t dur100ns = 0;
};

/// Tracks Apple Music's internal NowPlayingItem samples and decides when to push a clean SMTC timeline update.
class TimelineTracker {
public:
    static constexpr std::int64_t kTicksPerMs = 10'000;

    explicit TimelineTracker(std::int64_t offsetMs = 0) noexcept : offset100ns_(offsetMs * kTicksPerMs) {}

    void SetOffsetMs(std::int64_t offsetMs) noexcept { offset100ns_ = offsetMs * kTicksPerMs; }

    void Reset() noexcept {
        hasLast_ = false;
        last_ = {};
        prevTrackPos100ns_ = 0;
        sameTrackSamples_ = 0;
    }

    /// Returns a sanitized timeline when an update should be published to SMTC.
    std::optional<SanitizedTimeline> OnSample(const TimelineSample& raw) noexcept {
        if (raw.dur100ns <= 0 && raw.pos100ns <= 0) {
            return std::nullopt;
        }

        const bool trackChanged = !hasLast_ || (raw.queueItemId != 0 && raw.queueItemId != last_.queueItemId)
            || (raw.queueItemId == 0 && raw.dur100ns != last_.dur100ns);

        if (trackChanged && hasLast_) {
            prevTrackPos100ns_ = last_.pos100ns;
            sameTrackSamples_ = 0;
        }

        std::int64_t pos = raw.pos100ns;
        const std::int64_t dur = std::max<std::int64_t>(0, raw.dur100ns);

        // Guard against track-swap stale position carryover (>5s and within 2.5s of previous song).
        if (trackChanged && hasLast_ && prevTrackPos100ns_ > 5000 * kTicksPerMs &&
            pos > 5000 * kTicksPerMs &&
            std::abs(pos - prevTrackPos100ns_) < 2500 * kTicksPerMs)
        {
            pos = 0;
        }

        pos += offset100ns_;
        if (pos < 0) pos = 0;
        if (dur > 0 && pos > dur) pos = dur;

        const bool statusChanged = !hasLast_ || raw.playing != last_.playing;
        const bool posChanged = !hasLast_ || raw.pos100ns != last_.pos100ns;
        const bool durChanged = !hasLast_ || raw.dur100ns != last_.dur100ns;

        if (!trackChanged && !statusChanged && !posChanged && !durChanged) {
            return std::nullopt;
        }

        last_ = raw;
        hasLast_ = true;
        ++sameTrackSamples_;

        return SanitizedTimeline{ pos, dur };
    }

private:
    std::int64_t offset100ns_ = 0;
    bool hasLast_ = false;
    TimelineSample last_{};
    std::int64_t prevTrackPos100ns_ = 0;
    std::uint32_t sameTrackSamples_ = 0;
};

/// Validates and clamps an incoming SMTC seek request against track capabilities and bounds.
/// Returns std::nullopt when seeking should be refused (e.g. live radio stream or non-seekable item).
inline std::optional<std::int64_t> SanitizeSeekTarget(
    std::int64_t requested100ns,
    std::int64_t offset100ns,
    std::int64_t dur100ns,
    bool canBePositioned,
    bool isRadioLiveStream) noexcept
{
    if (!canBePositioned || isRadioLiveStream || dur100ns <= 0) {
        return std::nullopt;
    }
    std::int64_t target = requested100ns - offset100ns;
    if (target < 0) target = 0;
    if (target > dur100ns) target = dur100ns;
    return target;
}

} // namespace amsmtc::logic
