#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "core/AnalysisService.h"
#include "core/TrackRecord.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <vector>

namespace
{

constexpr double kTwoPi = 6.28318530717958647692;

/**
 * Generates a realistic synthetic mono test track at 22050 Hz:
 * - Sharp 128 BPM kick/percussion pulse train (exponential pitch drop + attack transient)
 * - Sidechain-pumped A minor triad (A3, C4, E4, A4, C5, E5)
 */
std::vector<float> generateSynthetic128BpmAMinor(double durationSeconds,
                                                 double bpm = 128.0,
                                                 double sampleRate = yt2mp3::kAnalysisSampleRate)
{
    const std::size_t totalSamples = static_cast<std::size_t>(std::llround(durationSeconds * sampleRate));
    std::vector<float> buffer(totalSamples, 0.0f);

    const double beatIntervalSec = 60.0 / bpm;
    constexpr std::array<double, 6> kAMinorFreqs = {
        220.0000, // A3
        261.6256, // C4
        329.6276, // E4
        440.0000, // A4
        523.2511, // C5
        659.2551  // E5
    };

    double kickPhase = 0.0;
    for (std::size_t i = 0; i < totalSamples; ++i)
    {
        const double t = static_cast<double>(i) / sampleRate;
        const double beatPos = std::fmod(t, beatIntervalSec);

        // Kick transient (135 Hz -> 48 Hz sweep with crisp 12 ms attack and 90 ms decay)
        float kick = 0.0f;
        if (beatPos < 0.14)
        {
            const double instFreq = 48.0 + 87.0 * std::exp(-beatPos / 0.025);
            kickPhase += kTwoPi * instFreq / sampleRate;
            const double env = std::exp(-beatPos / 0.032);
            kick = static_cast<float>(0.55 * env * std::sin(kickPhase));
        }
        else
        {
            kickPhase = 0.0;
        }

        // Sidechain ducking envelope emphasizing the 128 BPM pulse
        const double sidechain = 0.35 + 0.65 * std::min(1.0, beatPos / 0.12);

        // Harmonic A minor chord
        double chord = 0.0;
        for (std::size_t k = 0; k < kAMinorFreqs.size(); ++k)
        {
            const double weight = 1.0 / (1.0 + 0.35 * static_cast<double>(k));
            chord += weight * std::sin(kTwoPi * kAMinorFreqs[k] * t);
        }
        chord *= (0.14 * sidechain);

        const float sample = std::clamp(kick + static_cast<float>(chord), -0.95f, 0.95f);
        buffer[i] = sample;
    }

    return buffer;
}

} // namespace

TEST_CASE("AnalysisService accurately extracts 2048 peaks, 128 BPM, and Am (8A) key", "[AnalysisService]")
{
    const auto pcm = generateSynthetic128BpmAMinor(30.0, 128.0);
    yt2mp3::AnalysisService service;

    const auto result = service.analyzePcmMono(pcm, yt2mp3::kAnalysisSampleRate);
    REQUIRE(result.success);
    CHECK(result.durationSeconds == Catch::Approx(30.0).margin(0.1));

    REQUIRE(result.peaks.size() == yt2mp3::kWaveformBins);
    bool hasNonZeroPeak = false;
    for (const auto& p : result.peaks)
    {
        CHECK(p.minVal <= p.maxVal);
        CHECK(p.minVal >= -1.0f);
        CHECK(p.maxVal <= 1.0f);
        if (p.maxVal > 0.1f || p.minVal < -0.1f)
            hasNonZeroPeak = true;
    }
    CHECK(hasNonZeroPeak);

    INFO("Detected BPM: " << result.bpm);
    CHECK(result.bpm == Catch::Approx(128.0).margin(2.0));

    INFO("Detected Key: " << result.key.standard << " (" << result.key.camelot << ")");
    REQUIRE(result.key.isValid());
    CHECK(result.key.code == yt2mp3::MusicalKeyCode::AMinor);
    CHECK(result.key.standard == "Am");
    CHECK(result.key.camelot == "8A");
}

TEST_CASE("AnalysisService benchmarks 3-minute and 10-minute tracks under 250 ms budget", "[AnalysisService][benchmark]")
{
    yt2mp3::AnalysisService service;

    // Warm up FFTW3 wisdom/planner once outside timed assertions so cold-plan overhead
    // does not skew steady-state DSP benchmarks.
    {
        const auto warmup = generateSynthetic128BpmAMinor(5.0, 128.0);
        const auto warmResult = service.analyzePcmMono(warmup, yt2mp3::kAnalysisSampleRate);
        REQUIRE(warmResult.success);
    }

    SECTION("3-minute track (180s @ 22050 Hz) finishes < 250 ms")
    {
        const auto pcm3m = generateSynthetic128BpmAMinor(180.0, 128.0);

        const auto start = std::chrono::steady_clock::now();
        const auto result = service.analyzePcmMono(pcm3m, yt2mp3::kAnalysisSampleRate);
        const auto end = std::chrono::steady_clock::now();

        const double wallMs = std::chrono::duration<double, std::milli>(end - start).count();
        INFO("3-minute track analysis elapsed: " << wallMs << " ms (reported: " << result.elapsedMs << " ms)");

        REQUIRE(result.success);
        REQUIRE(result.peaks.size() == yt2mp3::kWaveformBins);
        CHECK(result.durationSeconds == Catch::Approx(180.0).margin(0.25));
        CHECK(result.bpm == Catch::Approx(128.0).margin(2.0));
        CHECK(result.key.code == yt2mp3::MusicalKeyCode::AMinor);
        CHECK(wallMs < 250.0);
    }

    SECTION("10-minute track (600s @ 22050 Hz, smart windowing) finishes < 250 ms")
    {
        const auto pcm10m = generateSynthetic128BpmAMinor(600.0, 128.0);

        const auto start = std::chrono::steady_clock::now();
        const auto result = service.analyzePcmMono(pcm10m, yt2mp3::kAnalysisSampleRate);
        const auto end = std::chrono::steady_clock::now();

        const double wallMs = std::chrono::duration<double, std::milli>(end - start).count();
        INFO("10-minute track analysis elapsed: " << wallMs << " ms (reported: " << result.elapsedMs << " ms)");

        REQUIRE(result.success);
        REQUIRE(result.peaks.size() == yt2mp3::kWaveformBins);
        CHECK(result.durationSeconds == Catch::Approx(600.0).margin(0.5));
        CHECK(result.bpm == Catch::Approx(128.0).margin(2.0));
        CHECK(result.key.code == yt2mp3::MusicalKeyCode::AMinor);
        CHECK(wallMs < 250.0);
    }
}

TEST_CASE("AnalysisService handles empty and silent PCM buffers safely", "[AnalysisService]")
{
    yt2mp3::AnalysisService service;

    const auto emptyRes = service.analyzePcmMono({}, yt2mp3::kAnalysisSampleRate);
    CHECK_FALSE(emptyRes.success);

    std::vector<float> silence(static_cast<std::size_t>(yt2mp3::kAnalysisSampleRate * 4), 0.0f);
    const auto silenceRes = service.analyzePcmMono(silence, yt2mp3::kAnalysisSampleRate);
    REQUIRE(silenceRes.success);
    REQUIRE(silenceRes.peaks.size() == yt2mp3::kWaveformBins);
    CHECK(silenceRes.key.code == yt2mp3::MusicalKeyCode::Unknown);
    for (const auto& p : silenceRes.peaks)
    {
        CHECK(p.minVal == 0.0f);
        CHECK(p.maxVal == 0.0f);
    }
}
