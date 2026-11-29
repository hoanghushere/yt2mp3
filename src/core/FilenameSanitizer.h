#pragma once

#include <cstddef>
#include <string>

namespace yt2mp3
{

/**
 * Sanitizes a raw track title into a safe cross-platform filename stem:
 * - Strips/replaces illegal filesystem characters (/\:*?"<>|) and control chars
 * - Normalizes whitespace and consecutive separators to single underscores
 * - Avoids Windows reserved device names (CON, PRN, AUX, NUL, COM1..9, LPT1..9)
 * - Truncates cleanly at UTF-8 codepoint boundaries within maxBytes
 * - Falls back to "YT2MP3_Track" when the sanitized result would be empty
 */
std::string sanitizeTitle(const std::string& rawTitle, std::size_t maxBytes = 120);

/**
 * Formats the final MP3 filename:
 *   <SanitizedTitle>_<BPM>BPM_<Camelot>_<Key>.mp3
 * e.g. Track_Name_140BPM_8A_Am.mp3
 * - Integer BPM omits ".0" (e.g. 140BPM); fractional BPM uses 1 decimal (e.g. 128.5BPM)
 * - Missing or unknown BPM / key fields are omitted cleanly
 */
std::string formatTrackFilename(const std::string& rawTitle,
                                double bpm,
                                const std::string& keyCamelot,
                                const std::string& keyStandard);

/**
 * Convenience wrapper exposing static filename formatting helpers.
 */
struct FilenameSanitizer
{
    static std::string sanitizeTitle(const std::string& rawTitle, std::size_t maxBytes = 120)
    {
        return yt2mp3::sanitizeTitle(rawTitle, maxBytes);
    }

    static std::string formatTrackFilename(const std::string& rawTitle,
                                           double bpm,
                                           const std::string& keyCamelot,
                                           const std::string& keyStandard)
    {
        return yt2mp3::formatTrackFilename(rawTitle, bpm, keyCamelot, keyStandard);
    }
};

} // namespace yt2mp3
