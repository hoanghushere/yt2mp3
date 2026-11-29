#pragma once

#include "core/PipelineController.h"
#include "core/TrackRecord.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

class YT2MP3PluginEditor;

/**
 * Real-time safe JUCE AudioProcessor for YT2MP3.
 *
 * Audio-thread guarantees (AGENTS.md P0):
 * - juce::ScopedNoDenormals at top of processBlock()
 * - Zero heap allocations, zero locks/mutexes, zero file/process I/O in processBlock()
 * - Immediate relaxed-atomic fast-path exit when not auditioning (< 0.1% DSP load)
 * - Lock-free 3-slot SPSC AbstractFifo ring buffer fed by TimeSliceThread ("YT2MP3 ReadAhead")
 */
class YT2MP3AudioProcessor final : public juce::AudioProcessor
{
public:
    YT2MP3AudioProcessor();
    ~YT2MP3AudioProcessor() override;

    //==========================================================================
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    //==========================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    //==========================================================================
    const juce::String getName() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    //==========================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    //==========================================================================
    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    //==========================================================================
    // Audition Control API (Message / Control Thread)
    //==========================================================================
    bool loadAudioFile(const juce::String& filePath);
    void clearAudioFile();
    void playAudition();
    void pauseAudition();
    void stopAudition();
    void togglePlayPause();
    void seekToNormalized(double normalizedPosition);
    void seekToSeconds(double positionSeconds);

    //==========================================================================
    // Lock-Free Audition Telemetry (Safe from UI / Timer / Any Thread)
    //==========================================================================
    bool isAuditionPlaying() const noexcept;
    bool hasLoadedAudio() const noexcept;
    bool consumePlaybackEndedFlag() noexcept;
    double getPlayheadNormalized() const noexcept;
    double getPlayheadSeconds() const noexcept;
    double getLoadedDurationSeconds() const noexcept;
    juce::String getLoadedFilePath() const;

    void setPreviewGain(float linearGain) noexcept;
    float getPreviewGain() const noexcept;

    //==========================================================================
    // Pipeline, Settings & State Helpers
    //==========================================================================
    yt2mp3::PipelineController& getPipelineController() noexcept;
    const yt2mp3::PipelineController& getPipelineController() const noexcept;

    yt2mp3::AppSettings getAppSettings() const;
    void setAppSettings(const yt2mp3::AppSettings& settings);

    void setLastSourceUrl(const juce::String& url);
    juce::String getLastSourceUrl() const;

    void setCurrentTrackRecord(const yt2mp3::TrackRecord& record);
    yt2mp3::TrackRecord getCurrentTrackRecord() const;

    bool consumePendingRenameResume(const std::string& videoId,
                                    bool& outWasPlaying,
                                    double& outPosSeconds);

    static juce::String getDefaultCacheDirectory();

private:
    class AuditionEngine final : private juce::TimeSliceClient
    {
    public:
        static constexpr int kRingCapacity = 65536;
        static constexpr int kNumRings = 3;
        static constexpr int kFeedChunkSize = 2048;
        static constexpr int kInitialPrefillSamples = 8192;
        static constexpr int kFadeInSamples = 64;

        AuditionEngine();
        ~AuditionEngine() override;

        void shutdown();
        void prepare(double sampleRate, int maxBlockSize);
        void release();

        bool loadFile(const juce::String& filePath);
        void clearFile();
        bool releaseIfFileMatches(const juce::String& filePath,
                                  bool& outWasPlaying,
                                  double& outPosSeconds);
        void play();
        void pause();
        void stop();
        void seekToSeconds(double seconds);

        // Strictly lock-free & zero-allocation audio-thread render method.
        void renderBlock(juce::AudioBuffer<float>& outputBuffer) noexcept;

        bool isPlaying() const noexcept { return auditionPlaying.load(std::memory_order_relaxed); }
        bool isLoaded() const noexcept { return audioLoaded.load(std::memory_order_acquire); }
        bool consumePlaybackEnded() noexcept { return playbackEnded.exchange(false, std::memory_order_acq_rel); }
        double getPlayheadSeconds() const noexcept { return playheadSeconds.load(std::memory_order_relaxed); }
        double getDurationSeconds() const noexcept { return durationSeconds.load(std::memory_order_relaxed); }
        juce::String getLoadedFilePath() const;

        void setPreviewGain(float linearGain) noexcept;
        float getPreviewGain() const noexcept { return previewGain.load(std::memory_order_relaxed); }

    private:
        struct RingSlot
        {
            RingSlot();
            juce::AbstractFifo fifo { kRingCapacity };
            juce::AudioBuffer<float> audio { 2, kRingCapacity };
            std::vector<double> posSeconds;
            std::atomic<bool> eofReached { false };
        };

        int useTimeSlice() override;

        int findFreeRingIndexLocked() const noexcept;
        void rebuildResamplerLocked(double targetSeconds);
        int fillRingChunkLocked(RingSlot& slot, int maxSamples);
        void resetAndPrefillRingLocked(double targetSeconds);

        juce::TimeSliceThread readAheadThread { "YT2MP3 ReadAhead" };
        juce::AudioFormatManager formatManager;

        mutable std::mutex controlMutex;
        std::unique_ptr<juce::AudioFormatReaderSource> readerSource;
        std::unique_ptr<juce::ResamplingAudioSource> resamplerSource;
        juce::AudioBuffer<float> feederScratchBuffer { 2, kFeedChunkSize };
        juce::String currentFilePath;
        double readerSampleRate = 44100.0;
        double hostSampleRate = 44100.0;
        std::int64_t totalReaderSamples = 0;
        std::int64_t currentHostSamplePos = 0;
        bool sourceAtEof = false;

        std::array<RingSlot, kNumRings> rings;
        std::atomic<int> activeRingIdx { 0 };
        std::atomic<int> audioThreadReadingIdx { -1 };

        std::atomic<bool> auditionPlaying { false };
        std::atomic<bool> audioLoaded { false };
        std::atomic<bool> playbackEnded { false };
        std::atomic<float> previewGain { 1.0f };
        std::atomic<double> playheadSeconds { 0.0 };
        std::atomic<double> durationSeconds { 0.0 };

        // Audio-thread-only smoothing state (never accessed from other threads).
        int lastConsumedRingIdx = -1;
        int fadeInSamplesRemaining = 0;
        float currentSmoothedGain = 1.0f;
    };

    struct PendingRenameResume
    {
        bool active = false;
        std::string videoId;
        bool wasPlaying = false;
        double posSeconds = 0.0;
    };

    AuditionEngine auditionEngine;
    yt2mp3::PipelineController pipelineController;

    mutable std::mutex stateMutex;
    yt2mp3::TrackRecord currentTrackRecord;
    juce::String lastSourceUrl;
    PendingRenameResume pendingRenameResume;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(YT2MP3AudioProcessor)
};
