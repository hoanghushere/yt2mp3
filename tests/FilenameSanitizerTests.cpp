#include <catch2/catch_test_macros.hpp>

#include "core/FilenameSanitizer.h"

#include <array>
#include <cctype>
#include <cstdint>
#include <string>

namespace
{

bool isValidUtf8(const std::string& s)
{
    const auto* bytes = reinterpret_cast<const unsigned char*>(s.data());
    std::size_t i = 0;
    while (i < s.size())
    {
        const unsigned char b = bytes[i];
        std::size_t extra = 0;
        if (b <= 0x7F)
        {
            extra = 0;
        }
        else if ((b & 0xE0) == 0xC0 && b >= 0xC2)
        {
            extra = 1;
        }
        else if ((b & 0xF0) == 0xE0)
        {
            extra = 2;
        }
        else if ((b & 0xF8) == 0xF0 && b <= 0xF4)
        {
            extra = 3;
        }
        else
        {
            return false;
        }

        if (i + extra >= s.size())
            return false;

        for (std::size_t k = 1; k <= extra; ++k)
        {
            if ((bytes[i + k] & 0xC0) != 0x80)
                return false;
        }
        i += extra + 1;
    }
    return true;
}

bool containsIllegalFilenameChars(const std::string& s)
{
    static constexpr const char* kIllegal = "/\\:*?\"<>|";
    for (unsigned char ch : s)
    {
        if (ch < 0x20 || ch == 0x7F)
            return true;
        if (std::string(kIllegal).find(static_cast<char>(ch)) != std::string::npos)
            return true;
    }
    return false;
}

std::string toUpperAscii(std::string s)
{
    for (char& ch : s)
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return s;
}

} // namespace

TEST_CASE("FilenameSanitizer strips illegal and control characters and handles fallbacks", "[FilenameSanitizer]")
{
    SECTION("Illegal characters and control chars are removed")
    {
        const std::string dirty = "My/Track\\Name:With*Illegal?Chars\"<>|\x01\x1F\x7F!";
        const std::string clean = yt2mp3::sanitizeTitle(dirty);

        CHECK_FALSE(clean.empty());
        CHECK_FALSE(containsIllegalFilenameChars(clean));
    }

    SECTION("Empty or purely illegal strings fall back to YT2MP3_Track")
    {
        CHECK(yt2mp3::sanitizeTitle("") == "YT2MP3_Track");
        CHECK(yt2mp3::sanitizeTitle("   \t\n ") == "YT2MP3_Track");
        CHECK(yt2mp3::sanitizeTitle("///:::***?\"<>|") == "YT2MP3_Track");
    }

    SECTION("Windows reserved device names and trailing dots/spaces are neutralized")
    {
        const std::array<std::string, 9> reserved = {
            "CON", "prn", "Aux", "NUL", "com1", "COM9", "lpt1", "LPT9", "aux.txt"
        };

        for (const auto& name : reserved)
        {
            const std::string sanitized = yt2mp3::sanitizeTitle(name);
            INFO("Reserved input: " << name << " -> " << sanitized);
            CHECK_FALSE(sanitized.empty());
            CHECK(toUpperAscii(sanitized) != toUpperAscii(name));
        }

        CHECK(yt2mp3::sanitizeTitle("Track Name. . ") == "Track_Name");
        CHECK(yt2mp3::sanitizeTitle("Track.") == "Track");
        CHECK(yt2mp3::sanitizeTitle("...") == "YT2MP3_Track");
        CHECK(yt2mp3::sanitizeTitle(" . . ") == "YT2MP3_Track");
        CHECK(yt2mp3::sanitizeTitle("Sơn Tùng...  ") == "Sơn_Tùng");
    }
}

TEST_CASE("FilenameSanitizer preserves and truncates multi-byte UTF-8 without splitting codepoints", "[FilenameSanitizer]")
{
    const std::string vietnamese = "Sơn Tùng M-TP - Em Của Ngày Hôm Qua (Official Audio)";
    const std::string fullSanitized = yt2mp3::sanitizeTitle(vietnamese, 120);
    CHECK(isValidUtf8(fullSanitized));
    CHECK(fullSanitized.find("Sơn") != std::string::npos);

    const std::string emojiAndJapanese = "🎵東京ナイト_Synthwave_ミックス🎧🔥";
    for (std::size_t limit = 1; limit <= 40; ++limit)
    {
        const std::string truncated = yt2mp3::sanitizeTitle(emojiAndJapanese, limit);
        INFO("Truncate limit: " << limit << " -> " << truncated);
        CHECK(truncated.size() <= limit);
        CHECK(isValidUtf8(truncated));
        CHECK_FALSE(containsIllegalFilenameChars(truncated));
    }
}

TEST_CASE("FilenameSanitizer formats <Title>_<BPM>BPM_<Camelot>_<Key>.mp3 including half/double BPM", "[FilenameSanitizer]")
{
    const std::string standard = yt2mp3::formatTrackFilename("Track Name", 140.0, "8A", "Am");
    CHECK(standard == "Track_Name_140BPM_8A_Am.mp3");
    CHECK_FALSE(containsIllegalFilenameChars(standard));

    const std::string halved = yt2mp3::formatTrackFilename("Track Name", 70.0, "8A", "Am");
    CHECK(halved == "Track_Name_70BPM_8A_Am.mp3");

    const std::string fractional = yt2mp3::formatTrackFilename("Track Name", 70.5, "8A", "Am");
    CHECK(fractional == "Track_Name_70.5BPM_8A_Am.mp3");

    const std::string doubled = yt2mp3::formatTrackFilename("Track Name", 280.0, "8A", "Am");
    CHECK(doubled == "Track_Name_280BPM_8A_Am.mp3");

    const std::string unknownKey = yt2mp3::formatTrackFilename("Ambient Texture", 120.0, "", "Unknown");
    CHECK(unknownKey == "Ambient_Texture_120BPM.mp3");
}
