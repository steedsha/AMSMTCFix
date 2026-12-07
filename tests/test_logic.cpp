#include "../src/SmtcLogic.h"

#include <cassert>
#include <cstdio>

using namespace amsmtc::logic;

int main() {
    // 1. Splits Apple Music's "Artist — Album" when AlbumTitle is empty
    {
        auto m = NormalizeMetadata(L"Green Light", L"Lorde \u2014 Melodrama", L"");
        assert(m.changed);
        assert(!m.isIdlePlaceholder);
        assert(m.title == L"Green Light");
        assert(m.artist == L"Lorde");
        assert(m.album == L"Melodrama");
    }

    // 2. Preserves already-populated album and normal hyphenated artist names
    {
        auto m = NormalizeMetadata(L"Song", L"A-Ha", L"Hunting High and Low");
        assert(!m.changed);
        assert(m.artist == L"A-Ha");
        assert(m.album == L"Hunting High and Low");
    }

    // 3. Prefers explicit internal artist/album when both are present
    {
        auto m = NormalizeMetadata(L"Track", L"Artist \u2014 Album (Deluxe)", L"", L"Artist", L"Album (Deluxe)");
        assert(m.changed);
        assert(m.artist == L"Artist");
        assert(m.album == L"Album (Deluxe)");
    }

    // 4. Clears idle placeholders across languages (static fallback, dynamic localized string, and player-idle state)
    {
        auto zh = NormalizeMetadata(L"\u672a\u5728\u64ad\u653e", L"", L"");
        assert(zh.isIdlePlaceholder && zh.changed && zh.title.empty());

        auto en = NormalizeMetadata(L"Not Playing", L"", L"");
        assert(en.isIdlePlaceholder && en.changed && en.title.empty());

        // Korean / French / German via dynamically loaded SMTCPlayer_NotPlaying string
        auto ko = NormalizeMetadata(L"\uc7ac\uc0dd \uc911\uc774 \uc544\ub2d8", L"", L"", L"", L"", false, L"\uc7ac\uc0dd \uc911\uc774 \uc544\ub2d8");
        assert(ko.isIdlePlaceholder && ko.changed && ko.title.empty());

        auto fr = NormalizeMetadata(L"Aucune lecture", L"", L"", L"", L"", false, L"Aucune lecture");
        assert(fr.isIdlePlaceholder && fr.changed && fr.title.empty());

        // Any arbitrary future language when Player reports idle/placeholder
        auto anyIdle = NormalizeMetadata(L"Arbitrary Localized Idle", L"", L"", L"", L"", true, L"");
        assert(anyIdle.isIdlePlaceholder && anyIdle.changed && anyIdle.title.empty());

        // Must NOT clear a real untagged track when player is not idle
        auto untagged = NormalizeMetadata(L"My Untagged Demo", L"", L"", L"", L"", false, L"Not Playing");
        assert(!untagged.isIdlePlaceholder && !untagged.changed && untagged.title == L"My Untagged Demo");
    }

    // 4b. Multilingual Artist/Album separators: NBSP (French), En-Dash (EU), RTL bidi marks, and safe non-splitting of ASCII '-'
    {
        auto frNbsp = NormalizeMetadata(L"Get Lucky", L"Daft Punk\u00A0\u2014 Random Access Memories", L"");
        assert(frNbsp.changed && frNbsp.artist == L"Daft Punk" && frNbsp.album == L"Random Access Memories");

        auto euEnDash = NormalizeMetadata(L"Sonne", L"Rammstein \u2013 Mutter", L"");
        assert(euEnDash.changed && euEnDash.artist == L"Rammstein" && euEnDash.album == L"Mutter");

        auto rtlBidi = NormalizeMetadata(L"Track", L"Fairuz \u2013\u200F Kifak Inta", L"");
        assert(rtlBidi.changed && rtlBidi.artist == L"Fairuz" && rtlBidi.album == L"Kifak Inta");

        auto asciiHyphen = NormalizeMetadata(L"Track", L"Jay-Z - Live", L"");
        assert(!asciiHyphen.changed && asciiHyphen.artist == L"Jay-Z - Live" && asciiHyphen.album.empty());
    }

    // 5. TimelineTracker deduplicates unchanged samples and guards stale track-swap positions
    {
        constexpr int64_t ms = TimelineTracker::kTicksPerMs;
        TimelineTracker tr(0);

        auto s1 = tr.OnSample({ 75951 * ms, 234652 * ms, 100, true });
        assert(s1.has_value() && s1->pos100ns == 75951 * ms && s1->dur100ns == 234652 * ms);

        // Identical sample -> no duplicate push
        auto dup = tr.OnSample({ 75951 * ms, 234652 * ms, 100, true });
        assert(!dup.has_value());

        // Next precise millisecond tick -> emits
        auto s2 = tr.OnSample({ 76974 * ms, 234652 * ms, 100, true });
        assert(s2.has_value() && s2->pos100ns == 76974 * ms);

        // Track swap with stale carryover position (within 2.5s of previous song's 76974ms) -> clamped to 0
        auto swap = tr.OnSample({ 77000 * ms, 210000 * ms, 101, true });
        assert(swap.has_value() && swap->pos100ns == 0 && swap->dur100ns == 210000 * ms);

        // Pause state change with same pos -> emits so LastUpdatedTime refreshes
        auto pause = tr.OnSample({ 77000 * ms, 210000 * ms, 101, false });
        assert(pause.has_value());
    }

    // 6. Offset clamping
    {
        constexpr int64_t ms = TimelineTracker::kTicksPerMs;
        TimelineTracker tr(-200);
        auto s = tr.OnSample({ 100 * ms, 200000 * ms, 1, true });
        assert(s.has_value() && s->pos100ns == 0);
    }

    // 7. Seek sanitization: rejects live radio / non-seekable, clamps bounds & subtracts offset
    {
        constexpr int64_t ms = TimelineTracker::kTicksPerMs;
        assert(!SanitizeSeekTarget(10000 * ms, 0, 200000 * ms, false, false).has_value());
        assert(!SanitizeSeekTarget(10000 * ms, 0, 200000 * ms, true, true).has_value());
        assert(!SanitizeSeekTarget(10000 * ms, 0, 0, true, false).has_value());

        auto clampedLow = SanitizeSeekTarget(100 * ms, 500 * ms, 200000 * ms, true, false);
        assert(clampedLow.has_value() && *clampedLow == 0);

        auto clampedHigh = SanitizeSeekTarget(250000 * ms, 0, 200000 * ms, true, false);
        assert(clampedHigh.has_value() && *clampedHigh == 200000 * ms);

        auto normal = SanitizeSeekTarget(60000 * ms, 200 * ms, 200000 * ms, true, false);
        assert(normal.has_value() && *normal == 59800 * ms);
    }

    printf("ALL SmtcLogic TESTS PASSED.\n");
    return 0;
}
