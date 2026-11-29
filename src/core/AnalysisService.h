#pragma once

#include "TrackRecord.h"

#include <juce_core/juce_core.h>

#include <cstddef>
#include <string>
#include <vector>

namespace yt2mp3
{

struct AnalysisResult
{
    std::vector<PeakPair> peaks;
    double bpm = 0.0;
    KeyInfo key;
    double durationSeconds = 0.0;
    double elapsedMs = 0.0;
    bool success = false;
    std::string errorMessage;
};

/**
 * Parallel multi-core DSP analyzer operating directly on an in-memory
 * 22050 Hz mono float32 PCM buffer (Zero-Waste Single-Pass architecture).
 */
class AnalysisService
{
public:
    /**
     * Runs Waveform Peaks (SIMD), MiniBPM (70..180 BPM), and libkeyfinder
     * concurrently across CPU cores. Uses sharedPool when provided (with
     * deadlock-free work-stealing fallback), or std::async otherwise.
     */
    AnalysisResult analyzePcmMono(const std::vector<float>& pcmSamples,
                                  double sampleRate = kAnalysisSampleRate,
                                  juce::ThreadPool* sharedPool = nullptr) const;

    /**
     * Computes numBins min/max amplitude pairs using JUCE SIMD
     * FloatVectorOperations::findMinAndMax().
     */
    static std::vector<PeakPair> computeWaveformPeaks(const float* samples,
                                                      std::size_t numSamples,
                                                      std::size_t numBins = kWaveformBins);

    /**
     * Estimates tempo in BPM (70.0..180.0 range) via MiniBPM, applying 120s
     * centered smart windowing for tracks longer than 300 seconds.
     */
    static double detectBpm(const float* samples,
                            std::size_t numSamples,
                            double sampleRate);

    /**
     * Estimates musical key via libkeyfinder (FFTW3 planner mutex-guarded),
     * applying 120s centered smart windowing for tracks longer than 300 seconds.
     */
    static KeyInfo detectKey(const float* samples,
                             std::size_t numSamples,
                             double sampleRate);
};

} // namespace yt2mp3
