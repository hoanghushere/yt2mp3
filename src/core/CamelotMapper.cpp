#include "CamelotMapper.h"

#include <array>
#include <cctype>
#include <cstddef>
#include <string_view>

namespace yt2mp3
{
namespace
{

struct KeyTableEntry
{
    MusicalKeyCode code;
    std::string_view standard;
    std::string_view camelot;
};

// Canonical 24-key lookup indexed directly by KeyFinder::key_t / MusicalKeyCode (0..23).
// Standard Camelot wheel mapping:
//   8A/8B  = Am / C      9A/9B  = Em / G      10A/10B = Bm / D
//   11A/11B = F#m(Gbm)/A 12A/12B = C#m(Dbm)/E 1A/1B  = G#m(Abm) / B
//   2A/2B  = Ebm / Gb    3A/3B  = Bbm / Db    4A/4B  = Fm / Ab
//   5A/5B  = Cm / Eb     6A/6B  = Gm / Bb     7A/7B  = Dm / F
constexpr std::array<KeyTableEntry, 24> kKeyTable { {
    { MusicalKeyCode::AMajor,  "A",   "11B" }, // 0
    { MusicalKeyCode::AMinor,  "Am",  "8A"  }, // 1
    { MusicalKeyCode::BbMajor, "Bb",  "6B"  }, // 2
    { MusicalKeyCode::BbMinor, "Bbm", "3A"  }, // 3
    { MusicalKeyCode::BMajor,  "B",   "1B"  }, // 4
    { MusicalKeyCode::BMinor,  "Bm",  "10A" }, // 5
    { MusicalKeyCode::CMajor,  "C",   "8B"  }, // 6
    { MusicalKeyCode::CMinor,  "Cm",  "5A"  }, // 7
    { MusicalKeyCode::DbMajor, "Db",  "3B"  }, // 8
    { MusicalKeyCode::DbMinor, "Dbm", "12A" }, // 9
    { MusicalKeyCode::DMajor,  "D",   "10B" }, // 10
    { MusicalKeyCode::DMinor,  "Dm",  "7A"  }, // 11
    { MusicalKeyCode::EbMajor, "Eb",  "5B"  }, // 12
    { MusicalKeyCode::EbMinor, "Ebm", "2A"  }, // 13
    { MusicalKeyCode::EMajor,  "E",   "12B" }, // 14
    { MusicalKeyCode::EMinor,  "Em",  "9A"  }, // 15
    { MusicalKeyCode::FMajor,  "F",   "7B"  }, // 16
    { MusicalKeyCode::FMinor,  "Fm",  "4A"  }, // 17
    { MusicalKeyCode::GbMajor, "Gb",  "2B"  }, // 18
    { MusicalKeyCode::GbMinor, "Gbm", "11A" }, // 19
    { MusicalKeyCode::GMajor,  "G",   "9B"  }, // 20
    { MusicalKeyCode::GMinor,  "Gm",  "6A"  }, // 21
    { MusicalKeyCode::AbMajor, "Ab",  "4B"  }, // 22
    { MusicalKeyCode::AbMinor, "Abm", "1A"  }, // 23
} };

KeyInfo makeKeyInfo(const KeyTableEntry& entry) noexcept
{
    KeyInfo info;
    info.code = entry.code;
    info.standard.assign(entry.standard);
    info.camelot.assign(entry.camelot);
    return info;
}

bool isAsciiSpace(char ch) noexcept
{
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\v' || ch == '\f';
}

char toLowerAscii(char ch) noexcept
{
    return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
}

// Pitch class offsets relative to A = 0 (matching MusicalKeyCode ordering: pitch * 2 + isMinor).
int pitchClassFromNoteLetter(char lowerLetter) noexcept
{
    switch (lowerLetter)
    {
        case 'a': return 0;
        case 'b': return 2;
        case 'c': return 3;
        case 'd': return 5;
        case 'e': return 7;
        case 'f': return 8;
        case 'g': return 10;
        default:  return -1;
    }
}

} // namespace

KeyInfo mapKeyFinderCode(int keyFinderKeyValue) noexcept
{
    if (keyFinderKeyValue < 0 || keyFinderKeyValue >= static_cast<int>(kKeyTable.size()))
        return KeyInfo{};

    return makeKeyInfo(kKeyTable[static_cast<std::size_t>(keyFinderKeyValue)]);
}

KeyInfo mapMusicalKeyCode(MusicalKeyCode code) noexcept
{
    const auto idx = static_cast<std::size_t>(code);
    if (idx >= kKeyTable.size())
        return KeyInfo{};

    return makeKeyInfo(kKeyTable[idx]);
}

KeyInfo mapStandardName(const std::string& standardName) noexcept
{
    std::size_t begin = 0;
    std::size_t end = standardName.size();
    while (begin < end && isAsciiSpace(standardName[begin]))
        ++begin;
    while (end > begin && isAsciiSpace(standardName[end - 1]))
        --end;

    if (begin >= end || (end - begin) > 32)
        return KeyInfo{};

    const std::string_view trimmed(standardName.data() + begin, end - begin);

    const int basePitch = pitchClassFromNoteLetter(toLowerAscii(trimmed[0]));
    if (basePitch < 0)
        return KeyInfo{};

    std::size_t pos = 1;
    int semitoneOffset = 0;

    if (pos < trimmed.size())
    {
        const char ch = trimmed[pos];
        if (ch == '#')
        {
            semitoneOffset = 1;
            ++pos;
        }
        else if (ch == 'b' || ch == 'B')
        {
            semitoneOffset = -1;
            ++pos;
        }
        else if (pos + 2 < trimmed.size()
                 && static_cast<unsigned char>(trimmed[pos]) == 0xE2
                 && static_cast<unsigned char>(trimmed[pos + 1]) == 0x99)
        {
            // UTF-8 sharp (♯ U+266F = E2 99 AF) or flat (♭ U+266D = E2 99 AD)
            const auto third = static_cast<unsigned char>(trimmed[pos + 2]);
            if (third == 0xAF)
            {
                semitoneOffset = 1;
                pos += 3;
            }
            else if (third == 0xAD)
            {
                semitoneOffset = -1;
                pos += 3;
            }
        }
    }

    while (pos < trimmed.size() && (isAsciiSpace(trimmed[pos]) || trimmed[pos] == '-' || trimmed[pos] == '_'))
        ++pos;

    std::array<char, 16> qualityBuf {};
    std::size_t qualityLen = 0;
    while (pos < trimmed.size())
    {
        const char ch = trimmed[pos++];
        if (isAsciiSpace(ch))
            continue;
        if (qualityLen >= qualityBuf.size())
            return KeyInfo{};
        qualityBuf[qualityLen++] = toLowerAscii(ch);
    }

    const std::string_view quality(qualityBuf.data(), qualityLen);
    bool isMinor = false;

    if (quality.empty() || quality == "maj" || quality == "major")
    {
        isMinor = false;
    }
    else if (quality == "m" || quality == "min" || quality == "minor")
    {
        isMinor = true;
    }
    else
    {
        return KeyInfo{};
    }

    const int pitch = (basePitch + semitoneOffset + 12) % 12;
    const int keyIndex = pitch * 2 + (isMinor ? 1 : 0);
    return mapKeyFinderCode(keyIndex);
}

} // namespace yt2mp3
