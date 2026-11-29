#pragma once

#include "TrackRecord.h"

#include <string>

namespace yt2mp3
{

/**
 * Maps a raw libkeyfinder KeyFinder::key_t integer code (0..23, 24 = SILENCE)
 * to canonical KeyInfo with Standard and Camelot wheel notations.
 * Invalid or silent codes map to MusicalKeyCode::Unknown.
 */
KeyInfo mapKeyFinderCode(int keyFinderKeyValue) noexcept;

/**
 * Maps a MusicalKeyCode enum value (0..23, Unknown = 24) to KeyInfo
 * in O(1) time using a static lookup table.
 */
KeyInfo mapMusicalKeyCode(MusicalKeyCode code) noexcept;

/**
 * Parses a standard musical key name (including common enharmonic spellings
 * such as "F#m"/"Gbm", "C#m"/"Dbm", "G#m"/"Abm", "A minor", etc.) into KeyInfo.
 * Returns Unknown KeyInfo when unrecognized.
 */
KeyInfo mapStandardName(const std::string& standardName) noexcept;

/**
 * Convenience namespace-like struct exposing static lookup entry points.
 */
struct CamelotMapper
{
    static KeyInfo mapKeyFinderCode(int keyFinderKeyValue) noexcept
    {
        return yt2mp3::mapKeyFinderCode(keyFinderKeyValue);
    }

    static KeyInfo mapMusicalKeyCode(MusicalKeyCode code) noexcept
    {
        return yt2mp3::mapMusicalKeyCode(code);
    }

    static KeyInfo mapStandardName(const std::string& standardName) noexcept
    {
        return yt2mp3::mapStandardName(standardName);
    }
};

} // namespace yt2mp3
