#pragma once

#include "PluginProcessor.h"
#include "core/TrackRecord.h"
#include "ui/HistoryStrip.h"
#include "ui/LookAndFeel.h"
#include "ui/MetadataBar.h"
#include "ui/SettingsOverlay.h"
#include "ui/UrlInputBar.h"
#include "ui/WaveformView.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <string>

/**
 * Main plugin UI editor (640x360 default, 560x320 min) implementing Ableton Live 12
 * dark styling, 60 FPS offscreen-cached waveform, and Zero-Copy external Drag & Drop.
 */
class YT2MP3PluginEditor final : public juce::AudioProcessorEditor,
                                 public juce::DragAndDropContainer
{
public:
    explicit YT2MP3PluginEditor(YT2MP3AudioProcessor& p);
    ~YT2MP3PluginEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    yt2mp3::PipelineController::StatusCallback makeSafeStatusCallback();
    void handlePipelineStatus(const yt2mp3::PipelineStatus& status);
    void refreshHistoryStrip();
    void updateTransportControls();
    void setBusyUiState(bool isBusy);

    YT2MP3AudioProcessor& processorRef;

    // Must be declared first so it outlives all child components; cleared in ~YT2MP3PluginEditor().
    std::unique_ptr<yt2mp3::ui::AbletonLookAndFeel> lookAndFeel;
    juce::TooltipWindow tooltipWindow { this, 450 };

    yt2mp3::ui::UrlInputBar urlInputBar;
    yt2mp3::ui::MetadataBar metadataBar;
    yt2mp3::ui::WaveformView waveformView;
    yt2mp3::ui::HistoryStrip historyStrip;

    juce::TextButton playPauseButton { "Play" };
    juce::TextButton stopButton { "Stop" };
    juce::Label gainLabel;
    juce::Slider gainSlider;

    yt2mp3::ui::SettingsOverlay settingsOverlay;

    juce::Rectangle<int> transportCardBounds;
    juce::Rectangle<int> statusPillBounds;

    yt2mp3::PipelineStage currentStage = yt2mp3::PipelineStage::Idle;
    float currentProgress = 0.0f;
    juce::String currentStatusText { "Ready" };
    std::string currentLoadedVideoId;
    bool activeDownloadCleared = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(YT2MP3PluginEditor)
};
