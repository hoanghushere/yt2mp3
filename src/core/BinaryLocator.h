#pragma once

#include "core/TrackRecord.h"

#include <string>

namespace yt2mp3
{

struct ResolvedBinaries
{
    std::string ytdlpPath;
    std::string ffmpegPath;
    bool ytdlpIsNative = false;
    std::string diagnosticMessage;
};

/**
 * Resolves yt-dlp and ffmpeg binaries.
 * Checks explicit overrides in AppSettings first, then searches standard fast native/Homebrew/
 * system locations and $PATH while preferring non-PyInstaller yt-dlp executables when available.
 */
ResolvedBinaries locateBinaries(const AppSettings& settings);

} // namespace yt2mp3
