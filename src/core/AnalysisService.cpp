#include "AnalysisService.h"
#include "CamelotMapper.h"

#include <MiniBpm.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <keyfinder/fftadapter.h>
#include <keyfinder/keyclassifier.h>
#include <keyfinder/keyfinder.h>
#include <keyfinder/spectrumanalyser.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <system_error>
#include <utility>
#include <vector>

namespace yt2mp3
{
namespace
{

constexpr double kMinTempoBpm = 70.0;
constexpr double kMaxTempoBpm = 180.0;
constexpr double kBpmChunkThresholdSeconds = 48.0;
constexpr double kBpmTargetChunkSeconds = 42.0;
constexpr std::size_t kMaxBpmParallelChunks = 4;
constexpr float kSilenceRmsThreshold = 1.0e-6f;
constexpr double kPi = 3.14159265358979323846;

struct PcmWindow
{
    const float* data = nullptr;
    std::size_t numSamples = 0;
};

PcmWindow selectSmartWindow(const float* samples,
                            std::size_t numSamples,
                            double sampleRate) noexcept
{
    if (samples == nullptr || numSamples == 0 || !std::isfinite(sampleRate) || sampleRate <= 0.0)
        return {};

    const double durationSeconds = static_cast<double>(numSamples) / sampleRate;
    if (durationSeconds <= static_cast<double>(kSmartWindowThresholdSeconds))
        return { samples, numSamples };

    const double desiredSamples = static_cast<double>(kSmartWindowDurationSeconds) * sampleRate;
    if (!std::isfinite(desiredSamples) || desiredSamples <= 0.0)
        return { samples, numSamples };

    const auto windowSamples = static_cast<std::size_t>(std::llround(desiredSamples));
    if (windowSamples == 0 || windowSamples >= numSamples)
        return { samples, numSamples };

    const std::size_t startOffset = (numSamples - windowSamples) / 2;
    return { samples + startOffset, windowSamples };
}

double computeSliceRms(const float* samples, std::size_t numSamples) noexcept
{
    if (samples == nullptr || numSamples == 0)
        return 0.0;

    // Sample stride for fast silence detection across huge slices.
    const std::size_t step = (numSamples > 8192) ? (numSamples / 8192) : 1;
    double sumSq = 0.0;
    std::size_t count = 0;
    for (std::size_t i = 0; i < numSamples; i += step)
    {
        const float s = samples[i];
        if (std::isfinite(s))
        {
            const double d = static_cast<double>(s);
            sumSq += d * d;
        }
        ++count;
    }
    return (count > 0) ? std::sqrt(sumSq / static_cast<double>(count)) : 0.0;
}

double estimateBpmSingleChunk(const float* samples, std::size_t numSamples, double sampleRate)
{
    if (computeSliceRms(samples, numSamples) < static_cast<double>(kSilenceRmsThreshold))
        return 0.0;

    const auto minSamples = static_cast<std::size_t>((sampleRate * 6.0) / 550.0) + 2;
    if (numSamples <= minSamples)
        return 0.0;

    const std::size_t clampedSamples = (std::min)(
        numSamples,
        static_cast<std::size_t>((std::numeric_limits<int>::max)()));

    breakfastquay::MiniBPM estimator(static_cast<float>(sampleRate));
    estimator.setBPMRange(kMinTempoBpm, kMaxTempoBpm);

    const double bpm = estimator.estimateTempoOfSamples(
        samples,
        static_cast<int>(clampedSamples));

    if (!std::isfinite(bpm) || bpm <= 0.0)
        return 0.0;

    return bpm;
}

double selectConsensusBpm(const std::vector<double>& estimates, const std::vector<double>& weights)
{
    struct Candidate
    {
        double bpm = 0.0;
        double weight = 0.0;
    };

    std::vector<Candidate> valid;
    valid.reserve(estimates.size());
    for (std::size_t i = 0; i < estimates.size(); ++i)
    {
        if (std::isfinite(estimates[i]) && estimates[i] > 0.0)
            valid.push_back({ estimates[i], (i < weights.size()) ? weights[i] : 1.0 });
    }

    if (valid.empty())
        return 0.0;
    if (valid.size() == 1)
        return valid[0].bpm;

    std::size_t bestCount = 0;
    double bestScore = -1.0;
    std::vector<double> bestCluster;

    for (std::size_t i = 0; i < valid.size(); ++i)
    {
        const double anchor = valid[i].bpm;
        std::vector<double> cluster;
        double score = 0.0;

        for (std::size_t j = 0; j < valid.size(); ++j)
        {
            if (std::abs(valid[j].bpm - anchor) <= anchor * 0.025)
            {
                cluster.push_back(valid[j].bpm);
                score += valid[j].weight;
            }
        }

        if (cluster.size() > bestCount || (cluster.size() == bestCount && score > bestScore))
        {
            bestCount = cluster.size();
            bestScore = score;
            bestCluster = std::move(cluster);
        }
    }

    if (bestCluster.empty())
        return valid[0].bpm;

    std::sort(bestCluster.begin(), bestCluster.end());
    return bestCluster[bestCluster.size() / 2];
}

// Builds a normalized Hann-windowed sinc lowpass kernel for integer decimation.
std::vector<double> buildDecimationKernel(unsigned int factor, double sampleRate)
{
    if (factor <= 1)
        return { 1.0 };

    const int halfWidth = static_cast<int>(factor * 2);
    const std::size_t kernelSize = static_cast<std::size_t>(halfWidth * 2 + 1);
    std::vector<double> kernel(kernelSize, 0.0);

    const double cutoffNorm = (std::min)(0.45 / static_cast<double>(factor),
                                         (KeyFinder::getLastFrequency() * 1.012) / sampleRate);

    double sum = 0.0;
    for (int k = -halfWidth; k <= halfWidth; ++k)
    {
        const double sincVal = (k == 0)
            ? (2.0 * cutoffNorm)
            : (std::sin(2.0 * kPi * cutoffNorm * static_cast<double>(k)) / (kPi * static_cast<double>(k)));
        const double winPos = static_cast<double>(k + halfWidth) / static_cast<double>(kernelSize - 1);
        const double hann = 0.5 - 0.5 * std::cos(2.0 * kPi * winPos);
        const double coeff = sincVal * hann;
        kernel[static_cast<std::size_t>(k + halfWidth)] = coeff;
        sum += coeff;
    }

    if (sum != 0.0)
    {
        for (double& coeff : kernel)
            coeff /= sum;
    }

    return kernel;
}

template <typename T>
struct PoolTaskState
{
    std::atomic<bool> claimed { false };
    std::atomic<bool> completed { false };
    juce::WaitableEvent finishedEvent;
    T value {};
    std::exception_ptr error;
};

template <typename T, typename Fn>
void runPoolTask(const std::shared_ptr<PoolTaskState<T>>& state, Fn&& fn) noexcept
{
    if (state->claimed.exchange(true, std::memory_order_acq_rel))
        return;

    try
    {
        state->value = fn();
    }
    catch (...)
    {
        state->error = std::current_exception();
    }

    state->completed.store(true, std::memory_order_release);
    state->finishedEvent.signal();
}

// Ensures any caller waiting on finishedEvent unblocks if ThreadPool drops an unexecuted job.
template <typename T>
struct PoolDropGuard
{
    explicit PoolDropGuard(std::shared_ptr<PoolTaskState<T>> s)
        : state(std::move(s))
    {
    }

    ~PoolDropGuard()
    {
        if (state && !state->completed.load(std::memory_order_acquire))
            state->finishedEvent.signal();
    }

    std::shared_ptr<PoolTaskState<T>> state;
};

struct FftAdapterDeleter
{
    std::mutex* mutex = nullptr;

    void operator()(KeyFinder::FftAdapter* ptr) const noexcept
    {
        if (ptr == nullptr)
            return;

        if (mutex != nullptr)
        {
            std::lock_guard<std::mutex> lock(*mutex);
            delete ptr;
        }
        else
        {
            delete ptr;
        }
    }
};

} // namespace

std::vector<PeakPair> AnalysisService::computeWaveformPeaks(const float* samples,
                                                            std::size_t numSamples,
                                                            std::size_t numBins)
{
    if (numBins == 0)
        return {};

    std::vector<PeakPair> peaks(numBins, PeakPair{ 0.0f, 0.0f });
    if (samples == nullptr || numSamples == 0)
        return peaks;

    for (std::size_t bin = 0; bin < numBins; ++bin)
    {
        const auto start = static_cast<std::size_t>(
            (static_cast<std::uint64_t>(bin) * numSamples) / numBins);
        auto end = static_cast<std::size_t>(
            (static_cast<std::uint64_t>(bin + 1) * numSamples) / numBins);

        if (start >= numSamples)
            break;

        if (end <= start)
            end = (std::min)(numSamples, start + 1);

        const auto range = juce::FloatVectorOperations::findMinAndMax(
            samples + start,
            static_cast<std::size_t>(end - start));

        float minVal = range.getStart();
        float maxVal = range.getEnd();

        if (!std::isfinite(minVal))
            minVal = 0.0f;
        if (!std::isfinite(maxVal))
            maxVal = 0.0f;
        if (minVal > maxVal)
            std::swap(minVal, maxVal);

        peaks[bin] = PeakPair{ minVal, maxVal };
    }

    return peaks;
}

double AnalysisService::detectBpm(const float* samples,
                                  std::size_t numSamples,
                                  double sampleRate)
{
    if (samples == nullptr || numSamples == 0 || !std::isfinite(sampleRate) || sampleRate < 1000.0)
        return 0.0;

    const PcmWindow window = selectSmartWindow(samples, numSamples, sampleRate);
    if (window.data == nullptr || window.numSamples == 0)
        return 0.0;

    const double windowDuration = static_cast<double>(window.numSamples) / sampleRate;
    if (windowDuration <= kBpmChunkThresholdSeconds)
        return estimateBpmSingleChunk(window.data, window.numSamples, sampleRate);

    const std::size_t desiredChunks = static_cast<std::size_t>(
        std::ceil(windowDuration / kBpmTargetChunkSeconds));
    const std::size_t numChunks = std::clamp<std::size_t>(desiredChunks, 2, kMaxBpmParallelChunks);

    std::vector<std::future<double>> futures;
    futures.reserve(numChunks - 1);

    std::vector<double> weights(numChunks, 1.0);
    for (std::size_t c = 0; c < numChunks; ++c)
    {
        // Slightly prefer center chunks when breaking ties.
        const double distFromCenter = std::abs(static_cast<double>(c) - 0.5 * static_cast<double>(numChunks - 1));
        weights[c] = 1.0 + 0.25 / (1.0 + distFromCenter);
    }

    std::vector<double> estimates(numChunks, 0.0);

    try
    {
        for (std::size_t c = 1; c < numChunks; ++c)
        {
            const std::size_t start = (c * window.numSamples) / numChunks;
            const std::size_t end = ((c + 1) * window.numSamples) / numChunks;
            futures.push_back(std::async(
                std::launch::async,
                estimateBpmSingleChunk,
                window.data + start,
                end - start,
                sampleRate));
        }

        const std::size_t firstEnd = window.numSamples / numChunks;
        estimates[0] = estimateBpmSingleChunk(window.data, firstEnd, sampleRate);

        for (std::size_t c = 1; c < numChunks; ++c)
            estimates[c] = futures[c - 1].get();
    }
    catch (const std::system_error&)
    {
        for (std::size_t c = 0; c < numChunks; ++c)
        {
            const std::size_t start = (c * window.numSamples) / numChunks;
            const std::size_t end = ((c + 1) * window.numSamples) / numChunks;
            estimates[c] = estimateBpmSingleChunk(window.data + start, end - start, sampleRate);
        }
    }

    return selectConsensusBpm(estimates, weights);
}

KeyInfo AnalysisService::detectKey(const float* samples,
                                   std::size_t numSamples,
                                   double sampleRate)
{
    if (samples == nullptr || numSamples == 0 || !std::isfinite(sampleRate) || sampleRate < 4800.0)
        return KeyInfo{};

    const PcmWindow window = selectSmartWindow(samples, numSamples, sampleRate);
    if (window.data == nullptr || window.numSamples == 0)
        return KeyInfo{};

    const auto minSamples = static_cast<std::size_t>((std::max)(64.0, sampleRate * 0.1));
    if (window.numSamples < minSamples)
        return KeyInfo{};

    const auto clampedRate = static_cast<unsigned int>(std::llround(sampleRate));
    if (clampedRate < 4800u)
        return KeyInfo{};

    const double dsCutoff = KeyFinder::getLastFrequency() * 1.10;
    const unsigned int factor = (std::max)(
        1u,
        static_cast<unsigned int>(std::floor(sampleRate / 2.0 / dsCutoff)));
    const unsigned int outRate = (std::max)(1u, clampedRate / factor);

    // If outRate falls outside ChromaTransform's safe bounds, fall back to KeyFinder::keyOfAudio directly.
    const bool canUseDirectDownsample =
        (static_cast<double>(outRate) / 2.0 >= KeyFinder::getLastFrequency())
        && (static_cast<double>(outRate) / static_cast<double>(FFTFRAMESIZE)
            <= (KeyFinder::getFrequencyOfBand(1) - KeyFinder::getFrequencyOfBand(0)));

    try
    {
        static std::mutex keyFinderMutex;

        if (!canUseDirectDownsample)
        {
            const std::size_t clampedSamples = (std::min)(
                window.numSamples,
                static_cast<std::size_t>((std::numeric_limits<unsigned int>::max)()));

            KeyFinder::AudioData audioData;
            audioData.setChannels(1);
            audioData.setFrameRate(clampedRate);
            audioData.addToSampleCount(static_cast<unsigned int>(clampedSamples));
            audioData.resetIterators();

            for (std::size_t i = 0; i < clampedSamples; ++i)
            {
                const float sample = window.data[i];
                audioData.setSampleAtWriteIterator(
                    std::isfinite(sample) ? static_cast<double>(sample) : 0.0);
                audioData.advanceWriteIterator(1);
            }

            static KeyFinder::KeyFinder keyFinder;
            KeyFinder::key_t detectedKey = KeyFinder::SILENCE;
            {
                std::lock_guard<std::mutex> lock(keyFinderMutex);
                detectedKey = keyFinder.keyOfAudio(audioData);
            }
            return mapKeyFinderCode(static_cast<int>(detectedKey));
        }

        // Fast anti-aliased decimation into contiguous AudioData at ~4.4 kHz,
        // bypassing libkeyfinder's slow std::deque 161-tap scalar LPF pass.
        const std::size_t outCount = window.numSamples / factor;
        if (outCount == 0)
            return KeyInfo{};

        std::size_t paddedSamples = outCount;
        if (paddedSamples < FFTFRAMESIZE)
        {
            paddedSamples = FFTFRAMESIZE;
        }
        else
        {
            const std::size_t rem = (paddedSamples - FFTFRAMESIZE) % HOPSIZE;
            if (rem != 0)
                paddedSamples += (HOPSIZE - rem);
        }

        const std::size_t maxUint = static_cast<std::size_t>((std::numeric_limits<unsigned int>::max)());
        if (paddedSamples > maxUint)
            paddedSamples = maxUint;

        KeyFinder::AudioData decimated;
        decimated.setChannels(1);
        decimated.setFrameRate(outRate);
        decimated.addToSampleCount(static_cast<unsigned int>(paddedSamples));
        decimated.resetIterators();

        const std::vector<double> kernel = buildDecimationKernel(factor, sampleRate);
        const std::ptrdiff_t halfWidth = static_cast<std::ptrdiff_t>(kernel.size() / 2);
        const std::ptrdiff_t totalIn = static_cast<std::ptrdiff_t>(window.numSamples);
        const std::size_t usableOut = (std::min)(outCount, paddedSamples);

        for (std::size_t i = 0; i < usableOut; ++i)
        {
            double filtered = 0.0;
            if (factor <= 1)
            {
                const float s = window.data[i];
                filtered = std::isfinite(s) ? static_cast<double>(s) : 0.0;
            }
            else
            {
                const auto center = static_cast<std::ptrdiff_t>(i * factor);
                if (center >= halfWidth && center + halfWidth < totalIn)
                {
                    const float* base = window.data + (center - halfWidth);
                    for (std::size_t k = 0; k < kernel.size(); ++k)
                    {
                        const float s = base[k];
                        if (std::isfinite(s))
                            filtered += static_cast<double>(s) * kernel[k];
                    }
                }
                else
                {
                    for (std::ptrdiff_t k = -halfWidth; k <= halfWidth; ++k)
                    {
                        const std::ptrdiff_t idx = center + k;
                        if (idx >= 0 && idx < totalIn)
                        {
                            const float s = window.data[static_cast<std::size_t>(idx)];
                            if (std::isfinite(s))
                                filtered += static_cast<double>(s) * kernel[static_cast<std::size_t>(k + halfWidth)];
                        }
                    }
                }
            }

            decimated.setSampleAtWriteIterator(filtered);
            decimated.advanceWriteIterator(1);
        }

        static KeyFinder::ChromaTransformFactory ctFactory;
        static KeyFinder::TemporalWindowFactory twFactory;

        std::unique_ptr<KeyFinder::FftAdapter, FftAdapterDeleter> fftAdapter(
            nullptr, FftAdapterDeleter{ &keyFinderMutex });
        std::unique_ptr<KeyFinder::SpectrumAnalyser> analyser;
        {
            // Guard FFTW3 plan creation and shared KeyFinder factory/toneProfile initialization.
            std::lock_guard<std::mutex> lock(keyFinderMutex);
            (void) KeyFinder::toneProfileMajor();
            (void) KeyFinder::toneProfileMinor();
            fftAdapter.reset(new KeyFinder::FftAdapter(FFTFRAMESIZE));
            analyser = std::make_unique<KeyFinder::SpectrumAnalyser>(outRate, &ctFactory, &twFactory);
        }

        std::unique_ptr<KeyFinder::Chromagram> chromagram(
            analyser->chromagramOfWholeFrames(decimated, fftAdapter.get()));

        // Destroy FftAdapter under keyFinderMutex (RAII deleter also covers exceptions).
        fftAdapter.reset();

        const std::vector<double> chromaVector = chromagram->collapseToOneHop();
        KeyFinder::KeyClassifier classifier(KeyFinder::toneProfileMajor(), KeyFinder::toneProfileMinor());
        const KeyFinder::key_t detectedKey = classifier.classify(chromaVector);

        return mapKeyFinderCode(static_cast<int>(detectedKey));
    }
    catch (const std::exception&)
    {
        return KeyInfo{};
    }
}

AnalysisResult AnalysisService::analyzePcmMono(const std::vector<float>& pcmSamples,
                                               double sampleRate,
                                               juce::ThreadPool* sharedPool) const
{
    const auto startTime = std::chrono::steady_clock::now();

    AnalysisResult result;
    if (pcmSamples.empty())
    {
        result.errorMessage = "Cannot analyze empty PCM buffer.";
        return result;
    }

    if (!std::isfinite(sampleRate) || sampleRate <= 0.0)
    {
        result.errorMessage = "Invalid analysis sample rate.";
        return result;
    }

    const float* samples = pcmSamples.data();
    const std::size_t numSamples = pcmSamples.size();
    result.durationSeconds = static_cast<double>(numSamples) / sampleRate;

    try
    {
        if (sharedPool != nullptr)
        {
            auto keyState = std::make_shared<PoolTaskState<KeyInfo>>();

            sharedPool->addJob([keyState,
                                keyDropGuard = std::make_shared<PoolDropGuard<KeyInfo>>(keyState),
                                samples,
                                numSamples,
                                sampleRate]()
            {
                juce::ignoreUnused(keyDropGuard);
                runPoolTask(keyState, [samples, numSamples, sampleRate]()
                {
                    return detectKey(samples, numSamples, sampleRate);
                });
            });

            result.peaks = computeWaveformPeaks(samples, numSamples, kWaveformBins);
            result.bpm = detectBpm(samples, numSamples, sampleRate);

            // Work-steal key task if pool has 1 thread or is saturated, avoiding deadlock.
            runPoolTask(keyState, [samples, numSamples, sampleRate]()
            {
                return detectKey(samples, numSamples, sampleRate);
            });

            if (!keyState->completed.load(std::memory_order_acquire))
                keyState->finishedEvent.wait();

            if (!keyState->completed.load(std::memory_order_acquire))
                result.key = detectKey(samples, numSamples, sampleRate);
            else if (keyState->error != nullptr)
                std::rethrow_exception(keyState->error);
            else
                result.key = std::move(keyState->value);
        }
        else
        {
            try
            {
                auto keyFuture = std::async(std::launch::async, detectKey, samples, numSamples, sampleRate);

                result.peaks = computeWaveformPeaks(samples, numSamples, kWaveformBins);
                result.bpm = detectBpm(samples, numSamples, sampleRate);
                result.key = keyFuture.get();
            }
            catch (const std::system_error&)
            {
                result.peaks = computeWaveformPeaks(samples, numSamples, kWaveformBins);
                result.bpm = detectBpm(samples, numSamples, sampleRate);
                result.key = detectKey(samples, numSamples, sampleRate);
            }
        }

        result.success = true;
    }
    catch (const std::exception& ex)
    {
        result.success = false;
        result.errorMessage = ex.what();
    }

    const auto endTime = std::chrono::steady_clock::now();
    result.elapsedMs = std::chrono::duration<double, std::milli>(endTime - startTime).count();
    return result;
}

} // namespace yt2mp3
