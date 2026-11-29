#include "FilenameSanitizer.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace yt2mp3
{
namespace
{

constexpr std::string_view kFallbackTitle = "YT2MP3_Track";

bool isIllegalFilenameChar(unsigned char ch) noexcept
{
    if (ch < 0x20 || ch == 0x7F)
        return true;

    switch (ch)
    {
        case '/':
        case '\\':
        case ':':
        case '*':
        case '?':
        case '"':
        case '<':
        case '>':
        case '|':
            return true;
        default:
            return false;
    }
}

bool isAsciiWhitespace(unsigned char ch) noexcept
{
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f';
}

char toUpperAscii(char ch) noexcept
{
    if (ch >= 'a' && ch <= 'z')
        return static_cast<char>(ch - ('a' - 'A'));
    return ch;
}

bool equalsIgnoreCase(std::string_view a, std::string_view b) noexcept
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (toUpperAscii(a[i]) != toUpperAscii(b[i]))
            return false;
    }
    return true;
}

bool isWindowsReservedDeviceName(std::string_view name) noexcept
{
    // Windows treats names matching reserved device stems (even before a '.') as reserved.
    const std::size_t dotPos = name.find('.');
    const std::string_view stem = (dotPos == std::string_view::npos) ? name : name.substr(0, dotPos);

    if (stem.empty() || stem.size() > 4)
        return false;

    static constexpr std::array<std::string_view, 4> kThreeCharNames {
        "CON", "PRN", "AUX", "NUL"
    };
    for (const auto reserved : kThreeCharNames)
    {
        if (equalsIgnoreCase(stem, reserved))
            return true;
    }

    if (stem.size() == 4 && stem[3] >= '1' && stem[3] <= '9')
    {
        const std::string_view prefix = stem.substr(0, 3);
        if (equalsIgnoreCase(prefix, "COM") || equalsIgnoreCase(prefix, "LPT"))
            return true;
    }

    return false;
}

// Returns UTF-8 sequence byte length (1..4) if valid at data[offset], or 0 if invalid.
std::size_t validUtf8SequenceLength(const std::string& data, std::size_t offset) noexcept
{
    const auto b0 = static_cast<unsigned char>(data[offset]);
    if (b0 <= 0x7F)
        return 1;

    std::size_t len = 0;
    std::uint32_t cp = 0;
    std::uint32_t minCp = 0;

    if ((b0 & 0xE0) == 0xC0)
    {
        len = 2;
        cp = static_cast<std::uint32_t>(b0 & 0x1Fu);
        minCp = 0x80;
    }
    else if ((b0 & 0xF0) == 0xE0)
    {
        len = 3;
        cp = static_cast<std::uint32_t>(b0 & 0x0Fu);
        minCp = 0x800;
    }
    else if ((b0 & 0xF8) == 0xF0)
    {
        len = 4;
        cp = static_cast<std::uint32_t>(b0 & 0x07u);
        minCp = 0x10000;
    }
    else
    {
        return 0;
    }

    if (offset + len > data.size())
        return 0;

    for (std::size_t i = 1; i < len; ++i)
    {
        const auto bx = static_cast<unsigned char>(data[offset + i]);
        if ((bx & 0xC0) != 0x80)
            return 0;
        cp = (cp << 6) | static_cast<std::uint32_t>(bx & 0x3Fu);
    }

    // Reject overlong encodings, UTF-16 surrogates, and out-of-range codepoints.
    if (cp < minCp || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
        return 0;

    return len;
}

void trimEdgeSeparators(std::string& s)
{
    while (!s.empty() && (s.front() == '_' || s.front() == '.' || isAsciiWhitespace(static_cast<unsigned char>(s.front()))))
        s.erase(s.begin());
    while (!s.empty() && (s.back() == '_' || s.back() == '.' || isAsciiWhitespace(static_cast<unsigned char>(s.back()))))
        s.pop_back();
}

std::string truncateUtf8Safe(const std::string& input, std::size_t maxBytes)
{
    if (maxBytes == 0 || input.empty())
        return {};
    if (input.size() <= maxBytes)
        return input;

    std::size_t pos = 0;
    while (pos < input.size())
    {
        const std::size_t seqLen = validUtf8SequenceLength(input, pos);
        if (seqLen == 0 || pos + seqLen > maxBytes)
            break;
        pos += seqLen;
    }

    return input.substr(0, pos);
}

std::string sanitizeToken(const std::string& rawToken)
{
    std::string out;
    out.reserve(rawToken.size());

    for (std::size_t i = 0; i < rawToken.size();)
    {
        const auto ch = static_cast<unsigned char>(rawToken[i]);
        if (ch <= 0x7F)
        {
            if (!isIllegalFilenameChar(ch) && !isAsciiWhitespace(ch))
                out.push_back(static_cast<char>(ch));
            ++i;
            continue;
        }

        const std::size_t seqLen = validUtf8SequenceLength(rawToken, i);
        if (seqLen == 0)
        {
            ++i;
            continue;
        }

        out.append(rawToken, i, seqLen);
        i += seqLen;
    }

    trimEdgeSeparators(out);
    return out;
}

std::string formatBpmSegment(double bpm)
{
    if (!std::isfinite(bpm) || bpm <= 0.0)
        return {};

    const double roundedTenths = std::round(bpm * 10.0);
    if (!std::isfinite(roundedTenths) || roundedTenths <= 0.0)
        return {};

    const auto tenthsInt = static_cast<long long>(roundedTenths);
    if (tenthsInt <= 0)
        return {};

    const long long whole = tenthsInt / 10;
    const long long frac = tenthsInt % 10;

    if (frac == 0)
        return std::to_string(whole) + "BPM";

    return std::to_string(whole) + "." + std::to_string(frac) + "BPM";
}

} // namespace

std::string sanitizeTitle(const std::string& rawTitle, std::size_t maxBytes)
{
    if (maxBytes == 0)
        return {};

    std::string cleaned;
    cleaned.reserve(rawTitle.size());

    bool pendingSeparator = false;
    for (std::size_t i = 0; i < rawTitle.size();)
    {
        const auto ch = static_cast<unsigned char>(rawTitle[i]);
        if (ch <= 0x7F)
        {
            if (isIllegalFilenameChar(ch) || isAsciiWhitespace(ch) || ch == '_')
            {
                if (!cleaned.empty())
                    pendingSeparator = true;
            }
            else
            {
                if (pendingSeparator)
                {
                    cleaned.push_back('_');
                    pendingSeparator = false;
                }
                cleaned.push_back(static_cast<char>(ch));
            }
            ++i;
            continue;
        }

        const std::size_t seqLen = validUtf8SequenceLength(rawTitle, i);
        if (seqLen == 0)
        {
            ++i;
            continue;
        }

        // Treat UTF-8 NBSP (C2 A0) as whitespace separator.
        if (seqLen == 2 && ch == 0xC2 && static_cast<unsigned char>(rawTitle[i + 1]) == 0xA0)
        {
            if (!cleaned.empty())
                pendingSeparator = true;
        }
        else
        {
            if (pendingSeparator)
            {
                cleaned.push_back('_');
                pendingSeparator = false;
            }
            cleaned.append(rawTitle, i, seqLen);
        }

        i += seqLen;
    }

    trimEdgeSeparators(cleaned);

    if (cleaned.size() > maxBytes)
    {
        cleaned = truncateUtf8Safe(cleaned, maxBytes);
        trimEdgeSeparators(cleaned);
    }

    if (cleaned.empty())
    {
        cleaned = truncateUtf8Safe(std::string(kFallbackTitle), maxBytes);
        trimEdgeSeparators(cleaned);
    }

    if (isWindowsReservedDeviceName(cleaned))
    {
        std::string prefixed = "track_" + cleaned;
        if (prefixed.size() <= maxBytes)
        {
            cleaned = std::move(prefixed);
        }
        else if (maxBytes >= cleaned.size() + 1)
        {
            cleaned = "_" + cleaned;
        }
        else
        {
            cleaned = truncateUtf8Safe("track_" + cleaned, maxBytes);
            trimEdgeSeparators(cleaned);
        }
    }

    return cleaned;
}

std::string formatTrackFilename(const std::string& rawTitle,
                                double bpm,
                                const std::string& keyCamelot,
                                const std::string& keyStandard)
{
    std::string filename = sanitizeTitle(rawTitle);

    if (const std::string bpmSegment = formatBpmSegment(bpm); !bpmSegment.empty())
    {
        filename.push_back('_');
        filename.append(bpmSegment);
    }

    const std::string cleanCamelot = sanitizeToken(keyCamelot);
    if (!cleanCamelot.empty()
        && !equalsIgnoreCase(cleanCamelot, "Unknown")
        && !equalsIgnoreCase(cleanCamelot, "SILENCE"))
    {
        filename.push_back('_');
        filename.append(cleanCamelot);
    }

    const std::string cleanStandard = sanitizeToken(keyStandard);
    if (!cleanStandard.empty()
        && !equalsIgnoreCase(cleanStandard, "Unknown")
        && !equalsIgnoreCase(cleanStandard, "SILENCE"))
    {
        filename.push_back('_');
        filename.append(cleanStandard);
    }

    filename.append(".mp3");
    return filename;
}

} // namespace yt2mp3
