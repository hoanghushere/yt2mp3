#pragma once

#include "core/TrackRecord.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace yt2mp3::ui
{

/**
 * High-performance 60 FPS waveform display.
 *
 * Performance guarantees (AGENTS.md P0 / ARCHITECTURE.md 2.4):
 * - Renders 2048 PeakPair bins onto an offscreen juce::Image cache ONLY when
 *   peaks data, placeholder text, or component bounds/scale change.
 * - Never iterates peak bins inside paint() during playhead frames.
 * - 60 Hz Timer runs ONLY while audition is playing (0% CPU when idle/paused).
 * - timerCallback() calls repaint(dirtyRect) strictly for the narrow vertical
 *   stripe covering old and new playhead positions.
 */
class WaveformView final : public juce::Component,
                           private juce::Timer
{
public:
    WaveformView();
    ~WaveformView() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;

    void setPeaks(std::vector<yt2mp3::PeakPair> newPeaks,
                  const juce::String& finalizedMp3Path = {});
    void setPlaceholderMessage(const juce::String& message);
    void clear();

    void setPlaying(bool isPlaying);
    bool isPlaying() const noexcept { return playingState; }

    void setPlayheadNormalized(double normalizedPosition);
    double getPlayheadNormalized() const noexcept { return playheadNorm; }

    std::function<double()> playheadNormalizedProvider;
    std::function<bool()> isPlayingProvider;
    std::function<void(double normalizedPosition)> onSeekRequested;
    std::function<void()> onPlaybackStoppedExternally;

private:
    class CornerDragGrip final : public juce::Component,
                                 public juce::SettableTooltipClient
    {
    public:
        CornerDragGrip();

        void setAudioFilePath(const juce::String& filePath);
        void paint(juce::Graphics& g) override;
        void mouseEnter(const juce::MouseEvent& event) override;
        void mouseExit(const juce::MouseEvent& event) override;
        void mouseDown(const juce::MouseEvent& event) override;
        void mouseDrag(const juce::MouseEvent& event) override;
        void mouseUp(const juce::MouseEvent& event) override;

    private:
        juce::String mp3FilePath;
        bool hovered = false;
        bool dragTriggered = false;
    };

    void timerCallback() override;
    void invalidateCache() noexcept;
    void rebuildWaveformCache(float scaleFactor);
    float normalizedToPixelX(double norm) const noexcept;
    void handleSeekAtPixelX(int pixelX);

    std::vector<yt2mp3::PeakPair> peaks;
    juce::String placeholderText { "Waveform preview appears here" };

    juce::Image cachedWaveformImage;
    bool waveformCacheValid = false;
    float cachedScaleFactor = 1.0f;
    int cachedLogicalWidth = 0;
    int cachedLogicalHeight = 0;

    bool playingState = false;
    double playheadNorm = 0.0;
    float lastPlayheadPixelX = 0.0f;
    bool isSeekingDrag = false;

    CornerDragGrip cornerDragGrip;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(WaveformView)
};

} // namespace yt2mp3::ui
