#include <catch2/catch_test_macros.hpp>

#include "core/CamelotMapper.h"

#include <array>
#include <set>
#include <string>

TEST_CASE("CamelotMapper maps all 24 KeyFinder codes bijectively to Camelot & Standard keys", "[CamelotMapper]")
{
    // Expected Camelot wheel positions matching KeyFinder::key_t (0..23):
    // 0: A, 1: Am, 2: Bb, 3: Bbm, 4: B, 5: Bm, 6: C, 7: Cm,
    // 8: Db, 9: Dbm/C#m, 10: D, 11: Dm, 12: Eb, 13: Ebm, 14: E, 15: Em,
    // 16: F, 17: Fm, 18: Gb/F#, 19: Gbm/F#m, 20: G, 21: Gm, 22: Ab, 23: Abm/G#m
    const std::array<std::string, 24> expectedCamelot = {
        "11B", "8A",  "6B",  "3A",  "1B",  "10A",
        "8B",  "5A",  "3B",  "12A", "10B", "7A",
        "5B",  "2A",  "12B", "9A",  "7B",  "4A",
        "2B",  "11A", "9B",  "6A",  "4B",  "1A"
    };

    std::set<std::string> seenCamelot;
    std::set<std::string> seenStandard;
    std::set<yt2mp3::MusicalKeyCode> seenCodes;

    for (int i = 0; i < 24; ++i)
    {
        const auto info = yt2mp3::mapKeyFinderCode(i);
        INFO("KeyFinder code index: " << i << " -> " << info.standard << " / " << info.camelot);

        REQUIRE(info.isValid());
        CHECK(static_cast<int>(info.code) == i);
        CHECK(info.camelot == expectedCamelot[static_cast<std::size_t>(i)]);

        CHECK(seenCamelot.insert(info.camelot).second);
        CHECK(seenStandard.insert(info.standard).second);
        CHECK(seenCodes.insert(info.code).second);

        const auto byEnum = yt2mp3::mapMusicalKeyCode(info.code);
        CHECK(byEnum == info);

        const auto byName = yt2mp3::mapStandardName(info.standard);
        CHECK(byName == info);
    }

    CHECK(seenCamelot.size() == 24);
    CHECK(seenStandard.size() == 24);
    CHECK(seenCodes.size() == 24);

    for (int num = 1; num <= 12; ++num)
    {
        CHECK(seenCamelot.count(std::to_string(num) + "A") == 1);
        CHECK(seenCamelot.count(std::to_string(num) + "B") == 1);
    }
}

TEST_CASE("CamelotMapper supports enharmonic standard names and handles Unknown/SILENCE", "[CamelotMapper]")
{
    SECTION("Enharmonic equivalents resolve to the same Camelot wheel slot")
    {
        CHECK(yt2mp3::mapStandardName("C#m").camelot == "12A");
        CHECK(yt2mp3::mapStandardName("Dbm").camelot == "12A");
        CHECK(yt2mp3::mapStandardName("F#m").camelot == "11A");
        CHECK(yt2mp3::mapStandardName("Gbm").camelot == "11A");
        CHECK(yt2mp3::mapStandardName("G#m").camelot == "1A");
        CHECK(yt2mp3::mapStandardName("Abm").camelot == "1A");
        CHECK(yt2mp3::mapStandardName("F#").camelot == "2B");
        CHECK(yt2mp3::mapStandardName("Gb").camelot == "2B");
        CHECK(yt2mp3::mapStandardName("D#m").camelot == "2A");
        CHECK(yt2mp3::mapStandardName("Ebm").camelot == "2A");
    }

    SECTION("SILENCE (24) and out-of-range inputs return Unknown")
    {
        const auto silence = yt2mp3::mapKeyFinderCode(24);
        CHECK(silence.code == yt2mp3::MusicalKeyCode::Unknown);
        CHECK_FALSE(silence.isValid());

        const auto neg = yt2mp3::mapKeyFinderCode(-1);
        CHECK(neg.code == yt2mp3::MusicalKeyCode::Unknown);
        CHECK_FALSE(neg.isValid());

        const auto high = yt2mp3::mapKeyFinderCode(99);
        CHECK(high.code == yt2mp3::MusicalKeyCode::Unknown);
        CHECK_FALSE(high.isValid());

        const auto unknownEnum = yt2mp3::mapMusicalKeyCode(yt2mp3::MusicalKeyCode::Unknown);
        CHECK(unknownEnum.code == yt2mp3::MusicalKeyCode::Unknown);
        CHECK_FALSE(unknownEnum.isValid());

        CHECK_FALSE(yt2mp3::mapStandardName("").isValid());
        CHECK_FALSE(yt2mp3::mapStandardName("Unknown").isValid());
        CHECK_FALSE(yt2mp3::mapStandardName("SILENCE").isValid());
        CHECK_FALSE(yt2mp3::mapStandardName("H#maj").isValid());
    }
}
