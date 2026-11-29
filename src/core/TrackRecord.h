#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace yt2mp3
{

inline constexpr std::size_t kWaveformBins = 2048;
inline constexpr double kAnalysisSampleRate = 22050.0;
inline constexpr std::size_t kMaxHistoryItems = 10;
inline constexpr std::size_t kSmartWindowThresholdSeconds = 300; // > 5 minutes
inline constexpr std::size_t kSmartWindowDurationSeconds = 120;  // 120s centered slice

/**
 * Min/max amplitude pair for a single waveform bin.
 * 2048 bins * 8 bytes = 16,384 bytes (16 KB .peaks cache file).
 */
struct PeakPair
{
    float minVal = 0.0f;
    float maxVal = 0.0f;

    bool operator==(const PeakPair& other) const noexcept = default;
};

static_assert(sizeof(PeakPair) == 8, "PeakPair must be tightly packed 8 bytes (2048 * 8 = 16 KB)");

/**
 * Canonical 24 chromatic major/minor keys matching libkeyfinder's KeyFinder::key_t
 * ordering (0..23) plus Unknown (24 / SILENCE).
 */
enum class MusicalKeyCode : std::uint8_t
{
    AMajor = 0,
    AMinor,
    BbMajor,
    BbMinor,
    BMajor,
    BMinor,
    CMajor,
    CMinor,
    DbMajor,
    DbMinor,
    DMajor,
    DMinor,
    EbMajor,
    EbMinor,
    EMajor,
    EMinor,
    FMajor,
    FMinor,
    GbMajor,
    GbMinor,
    GMajor,
    GMinor,
    AbMajor,
    AbMinor,
    Unknown = 24
};

/**
 * Musical key representation in both standard (e.g. "Am") and Camelot (e.g. "8A") notation.
 */
struct KeyInfo
{
    MusicalKeyCode code = MusicalKeyCode::Unknown;
    std::string standard;
    std::string camelot;

    bool isValid() const noexcept
    {
        return code != MusicalKeyCode::Unknown && !standard.empty() && !camelot.empty();
    }

    bool operator==(const KeyInfo& other) const noexcept = default;
};

/**
 * Persisted metadata record for a cached YouTube audio track.
 */
struct TrackRecord
{
    std::string videoId;
    std::string sourceUrl;
    std::string title;
    std::string mp3Path;
    std::string peaksPath;
    double bpm = 0.0;
    std::string keyStandard;
    std::string keyCamelot;
    double durationSeconds = 0.0;
    double sampleRate = kAnalysisSampleRate;
    std::int64_t lastAccessedEpochMs = 0;

    bool isValid() const noexcept
    {
        return !videoId.empty() && !mp3Path.empty();
    }
};

/**
 * Lifecycle stage of a single URL fetch -> download -> DSP analysis pipeline run.
 */
enum class PipelineStage : std::uint8_t
{
    Idle = 0,
    CheckingCache,
    Downloading,
    Analyzing,
    Ready,
    Cancelled,
    Error
};

inline constexpr bool isTerminalPipelineStage(PipelineStage stage) noexcept
{
    return stage == PipelineStage::Ready
        || stage == PipelineStage::Cancelled
        || stage == PipelineStage::Error;
}

/**
 * Snapshot passed asynchronously from worker threads to the UI (via callAsync).
 */
struct PipelineStatus
{
    PipelineStage stage = PipelineStage::Idle;
    float progress = 0.0f; // 0.0f .. 1.0f
    std::string title;
    std::string statusMessage;
    std::string errorMessage;
    bool cacheHit = false;
    double elapsedMs = 0.0;
    TrackRecord record;
    std::vector<PeakPair> peaks;
};

/**
 * User-configurable runtime settings stored with plugin state / preferences.
 */
struct AppSettings
{
    std::string cacheDirectory;
    std::string ytdlpPath;
    std::string ffmpegPath;

    bool operator==(const AppSettings& other) const noexcept = default;
};

} // namespace yt2mp3
