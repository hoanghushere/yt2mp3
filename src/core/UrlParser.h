#pragma once

#include <string>

namespace yt2mp3
{

struct ParsedYouTubeUrl
{
    bool valid = false;
    std::string videoId;
    std::string canonicalUrl;
};

/**
 * Extracts a canonical 11-character YouTube video ID in 0 ms with zero external processes.
 * Supports youtube.com/watch?v=, m.youtube.com/watch?v=, music.youtube.com/watch?v=,
 * youtu.be/, youtube.com/shorts/, youtube.com/live/, and youtube.com/embed/.
 */
ParsedYouTubeUrl parseYouTubeUrl(const std::string& input);

} // namespace yt2mp3
