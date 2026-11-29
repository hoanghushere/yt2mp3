#include "PluginEditor.h"
#include "core/BinaryLocator.h"

#include <algorithm>
#include <cmath>

YT2MP3PluginEditor::YT2MP3PluginEditor(YT2MP3AudioProcessor& p)
    : AudioProcessorEditor(&p),
      processorRef(p),
      lookAndFeel(std::make_unique<yt2mp3::ui::AbletonLookAndFeel>())
{
    setLookAndFeel(lookAndFeel.get());

    setResizable(true, true);
    setResizeLimits(560, 320, 1280, 720);
    setSize(640, 360);

    // Top URL input bar
    urlInputBar.setUrlText(processorRef.getLastSourceUrl(), false);
    urlInputBar.onFetchRequested = [this](const juce::String& url)
    {
        processorRef.setLastSourceUrl(url);
        activeDownloadCleared = false;
        processorRef.getPipelineController().startFetch(url.toStdString(), makeSafeStatusCallback());
    };
    urlInputBar.onCancelRequested = [this]
    {
        processorRef.getPipelineController().cancelCurrent();
    };
    urlInputBar.onSettingsRequested = [this]
    {
        settingsOverlay.openWithSettings(processorRef.getAppSettings());
    };
    addAndMakeVisible(urlInputBar);

    // Metadata bar + Drag Handle + BPM ÷2/×2
    metadataBar.onBpmHalveRequested = [this]
    {
        const auto& rec = metadataBar.getTrackRecord();
        if (!rec.videoId.empty())
            processorRef.getPipelineController().updateTrackBpmMultiplier(
                rec.videoId, 0.5, makeSafeStatusCallback());
    };
    metadataBar.onBpmDoubleRequested = [this]
    {
        const auto& rec = metadataBar.getTrackRecord();
        if (!rec.videoId.empty())
            processorRef.getPipelineController().updateTrackBpmMultiplier(
                rec.videoId, 2.0, makeSafeStatusCallback());
    };
    addAndMakeVisible(metadataBar);

    // 60 FPS cached offscreen waveform
    waveformView.isPlayingProvider = [this]() -> bool
    {
        return processorRef.isAuditionPlaying();
    };
    waveformView.playheadNormalizedProvider = [this]() -> double
    {
        return processorRef.getPlayheadNormalized();
    };
    waveformView.onSeekRequested = [this](double normalizedPosition)
    {
        processorRef.seekToNormalized(normalizedPosition);
    };
    waveformView.onPlaybackStoppedExternally = [this]
    {
        if (processorRef.consumePlaybackEndedFlag())
            waveformView.setPlayheadNormalized(1.0);
        else
            waveformView.setPlayheadNormalized(processorRef.getPlayheadNormalized());
        updateTransportControls();
    };
    addAndMakeVisible(waveformView);

    // Transport footer controls
    playPauseButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    playPauseButton.setTooltip("Play / Pause track audition through Ableton channel");
    playPauseButton.getProperties().set("yt2mp3_bold", true);
    playPauseButton.onClick = [this]
    {
        if (!processorRef.hasLoadedAudio())
            return;

        processorRef.togglePlayPause();
        const bool playing = processorRef.isAuditionPlaying();
        waveformView.setPlaying(playing);
        updateTransportControls();
    };
    addAndMakeVisible(playPauseButton);

    stopButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    stopButton.setTooltip("Stop audition and rewind to start");
    stopButton.onClick = [this]
    {
        processorRef.stopAudition();
        waveformView.setPlaying(false);
        waveformView.setPlayheadNormalized(0.0);
        updateTransportControls();
    };
    addAndMakeVisible(stopButton);

    gainLabel.setText("Gain", juce::dontSendNotification);
    gainLabel.setFont(yt2mp3::ui::makeFontOptions(11.5f, true));
    gainLabel.setColour(juce::Label::textColourId, yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kTextSecondary));
    gainLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(gainLabel);

    gainSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    gainSlider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    gainSlider.setRange(0.0, 1.5, 0.01);
    gainSlider.setDoubleClickReturnValue(true, 1.0);
    gainSlider.setValue(static_cast<double>(processorRef.getPreviewGain()), juce::dontSendNotification);
    gainSlider.setTooltip("Audition output gain (double-click to reset to 1.0x)");
    gainSlider.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    gainSlider.onValueChange = [this]
    {
        processorRef.setPreviewGain(static_cast<float>(gainSlider.getValue()));
    };
    addAndMakeVisible(gainSlider);

    // Recent tracks strip
    historyStrip.onTrackSelected = [this](const yt2mp3::TrackRecord& record)
    {
        if (!record.sourceUrl.empty())
        {
            const juce::String src(record.sourceUrl);
            urlInputBar.setUrlText(src, false);
            processorRef.setLastSourceUrl(src);
        }
        activeDownloadCleared = false;
        processorRef.getPipelineController().loadCachedTrack(record.videoId, makeSafeStatusCallback());
    };
    addAndMakeVisible(historyStrip);

    // Modal settings overlay (added last so it stays above all sibling views)
    settingsOverlay.onAutoDetectRequested = []() -> yt2mp3::ui::AutoDetectResult
    {
        const auto resolved = yt2mp3::locateBinaries(yt2mp3::AppSettings{});
        yt2mp3::ui::AutoDetectResult result;
        result.settings.ytdlpPath = resolved.ytdlpPath;
        result.settings.ffmpegPath = resolved.ffmpegPath;
        result.diagnosticMessage = juce::String(resolved.diagnosticMessage);
        return result;
    };
    settingsOverlay.onSettingsSaved = [this](const yt2mp3::AppSettings& updatedSettings)
    {
        processorRef.setAppSettings(updatedSettings);
        refreshHistoryStrip();
    };
    addChildComponent(settingsOverlay);

    // Restore initial state from processor/pipeline when opening editor
    refreshHistoryStrip();
    const auto latestStatus = processorRef.getPipelineController().getLatestStatus();
    if (latestStatus.stage != yt2mp3::PipelineStage::Idle)
    {
        handlePipelineStatus(latestStatus);
    }
    else
    {
        const auto savedRecord = processorRef.getCurrentTrackRecord();
        if (!savedRecord.videoId.empty())
        {
            processorRef.getPipelineController().loadCachedTrack(
                savedRecord.videoId, makeSafeStatusCallback());
        }
    }

    updateTransportControls();
}

YT2MP3PluginEditor::~YT2MP3PluginEditor()
{
    waveformView.setPlaying(false);
    setLookAndFeel(nullptr);
}

void YT2MP3PluginEditor::paint(juce::Graphics& g)
{
    g.fillAll(yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kBackground));

    // Transport footer surface card
    if (!transportCardBounds.isEmpty())
    {
        const auto card = transportCardBounds.toFloat().reduced(0.5f);
        g.setColour(yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kSurface));
        g.fillRoundedRectangle(card, 5.0f);
        g.setColour(yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kBorderSubtle));
        g.drawRoundedRectangle(card, 5.0f, 1.0f);
    }

    // Status pill & progress fill
    if (!statusPillBounds.isEmpty())
    {
        const auto pill = statusPillBounds.toFloat().reduced(0.5f);
        g.setColour(yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kBackgroundDeep));
        g.fillRoundedRectangle(pill, 4.0f);

        const bool isActive = (currentStage == yt2mp3::PipelineStage::CheckingCache
                               || currentStage == yt2mp3::PipelineStage::Downloading
                               || currentStage == yt2mp3::PipelineStage::Analyzing);

        if (isActive && currentProgress > 0.0f)
        {
            const float fillW = std::max(4.0f, pill.getWidth() * std::clamp(currentProgress, 0.0f, 1.0f));
            const auto fillRect = pill.withWidth(fillW);
            const juce::Graphics::ScopedSaveState saved(g);
            juce::Path clipPath;
            clipPath.addRoundedRectangle(pill, 4.0f);
            g.reduceClipRegion(clipPath);
            g.setColour(yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kAccentCyan).withAlpha(0.24f));
            g.fillRect(fillRect);
        }

        g.setColour(yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kBorderSubtle));
        g.drawRoundedRectangle(pill, 4.0f, 1.0f);

        juce::Colour dotColour = yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kTextMuted);
        juce::Colour textColour = yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kTextSecondary);

        switch (currentStage)
        {
            case yt2mp3::PipelineStage::Ready:
                dotColour = yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kSuccessGreen);
                textColour = yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kTextPrimary);
                break;
            case yt2mp3::PipelineStage::CheckingCache:
            case yt2mp3::PipelineStage::Downloading:
            case yt2mp3::PipelineStage::Analyzing:
                dotColour = yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kAccentCyan);
                textColour = yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kTextPrimary);
                break;
            case yt2mp3::PipelineStage::Cancelled:
                dotColour = yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kWarningAmber);
                textColour = yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kWarningAmber);
                break;
            case yt2mp3::PipelineStage::Error:
                dotColour = yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kErrorRed);
                textColour = yt2mp3::ui::Theme::colour(yt2mp3::ui::Theme::kErrorRed);
                break;
            case yt2mp3::PipelineStage::Idle:
                break;
        }

        const float dotSize = 6.0f;
        const float dotX = pill.getX() + 8.0f;
        const float dotY = pill.getCentreY() - dotSize * 0.5f;
        g.setColour(dotColour);
        g.fillEllipse(dotX, dotY, dotSize, dotSize);

        const auto textArea = statusPillBounds.withTrimmedLeft(18).reduced(4, 0);
        g.setColour(textColour);
        g.setFont(yt2mp3::ui::makeFontOptions(11.5f));
        g.drawFittedText("Status: " + currentStatusText,
                         textArea,
                         juce::Justification::centredLeft,
                         1,
                         0.82f);
    }
}

void YT2MP3PluginEditor::resized()
{
    auto area = getLocalBounds().reduced(8);
    const int gap = 6;

    urlInputBar.setBounds(area.removeFromTop(34));
    area.removeFromTop(gap);

    metadataBar.setBounds(area.removeFromTop(58));
    area.removeFromTop(gap);

    historyStrip.setBounds(area.removeFromBottom(34));
    area.removeFromBottom(gap);

    transportCardBounds = area.removeFromBottom(34);
    area.removeFromBottom(gap);

    waveformView.setBounds(area);

    // Lay out transport controls inside transportCardBounds
    auto tArea = transportCardBounds.reduced(6, 4);
    playPauseButton.setBounds(tArea.removeFromLeft(68));
    tArea.removeFromLeft(6);
    stopButton.setBounds(tArea.removeFromLeft(54));
    tArea.removeFromLeft(12);

    gainLabel.setBounds(tArea.removeFromLeft(32));
    gainSlider.setBounds(tArea.removeFromLeft(88));
    tArea.removeFromLeft(10);

    statusPillBounds = tArea;

    settingsOverlay.setBounds(getLocalBounds());
}

yt2mp3::PipelineController::StatusCallback YT2MP3PluginEditor::makeSafeStatusCallback()
{
    juce::Component::SafePointer<YT2MP3PluginEditor> safeThis(this);
    return [safeThis](const yt2mp3::PipelineStatus& status)
    {
        juce::MessageManager::callAsync([safeThis, status]()
        {
            if (safeThis != nullptr)
                safeThis->handlePipelineStatus(status);
        });
    };
}

void YT2MP3PluginEditor::handlePipelineStatus(const yt2mp3::PipelineStatus& status)
{
    currentStage = status.stage;
    currentProgress = status.progress;

    switch (status.stage)
    {
        case yt2mp3::PipelineStage::Idle:
        {
            setBusyUiState(false);
            activeDownloadCleared = false;
            currentStatusText = "Idle";
            break;
        }

        case yt2mp3::PipelineStage::CheckingCache:
        {
            setBusyUiState(true);
            currentStatusText = status.statusMessage.empty()
                                    ? "Checking cache..."
                                    : juce::String(status.statusMessage);
            break;
        }

        case yt2mp3::PipelineStage::Downloading:
        {
            setBusyUiState(true);
            if (!activeDownloadCleared)
            {
                activeDownloadCleared = true;
                processorRef.stopAudition();
                processorRef.clearAudioFile();
                waveformView.clear();
                metadataBar.clearTrack();
                currentLoadedVideoId.clear();
                updateTransportControls();
            }

            if (!status.title.empty())
                metadataBar.setPendingTitle(juce::String(status.title));

            waveformView.setPlaceholderMessage(
                status.title.empty()
                    ? "Downloading & converting MP3..."
                    : "Downloading: " + juce::String(status.title));

            const int pct = static_cast<int>(std::llround(std::clamp(status.progress, 0.0f, 1.0f) * 100.0f));
            currentStatusText = status.statusMessage.empty()
                                    ? juce::String::formatted("Downloading (%d%%)...", pct)
                                    : juce::String(status.statusMessage);
            break;
        }

        case yt2mp3::PipelineStage::Analyzing:
        {
            setBusyUiState(true);
            if (!status.title.empty())
                metadataBar.setPendingTitle(juce::String(status.title));

            waveformView.setPlaceholderMessage("Analyzing Waveform, BPM & Key...");
            currentStatusText = status.statusMessage.empty()
                                    ? "Analyzing BPM & Key..."
                                    : juce::String(status.statusMessage);
            break;
        }

        case yt2mp3::PipelineStage::Ready:
        {
            setBusyUiState(false);
            activeDownloadCleared = false;

            processorRef.setCurrentTrackRecord(status.record);
            metadataBar.setTrackRecord(status.record);

            const juce::String targetMp3Path = juce::String::fromUTF8(
                status.record.mp3Path.data(), static_cast<int>(status.record.mp3Path.size()));
            const juce::String alreadyLoadedPath = processorRef.getLoadedFilePath();

            bool resumeWasPlaying = false;
            double resumePosSeconds = 0.0;
            const bool hasPendingResume = processorRef.consumePendingRenameResume(
                status.record.videoId, resumeWasPlaying, resumePosSeconds);

            if (targetMp3Path.isNotEmpty() && alreadyLoadedPath != targetMp3Path)
            {
                const bool sameTrackRenamed = hasPendingResume
                                              || (!currentLoadedVideoId.empty()
                                                  && currentLoadedVideoId == status.record.videoId);
                if (!hasPendingResume && sameTrackRenamed)
                {
                    resumeWasPlaying = processorRef.isAuditionPlaying();
                    resumePosSeconds = processorRef.getPlayheadSeconds();
                }

                if (processorRef.loadAudioFile(targetMp3Path))
                {
                    if (sameTrackRenamed && resumePosSeconds > 0.0)
                    {
                        processorRef.seekToSeconds(resumePosSeconds);
                        waveformView.setPlayheadNormalized(processorRef.getPlayheadNormalized());
                    }
                    else
                    {
                        waveformView.setPlayheadNormalized(0.0);
                    }

                    if (resumeWasPlaying)
                        processorRef.playAudition();
                }
            }
            else
            {
                if (hasPendingResume)
                {
                    if (resumePosSeconds > 0.0)
                        processorRef.seekToSeconds(resumePosSeconds);
                    if (resumeWasPlaying)
                        processorRef.playAudition();
                }
                waveformView.setPlayheadNormalized(processorRef.getPlayheadNormalized());
            }

            currentLoadedVideoId = status.record.videoId;
            waveformView.setPeaks(status.peaks, targetMp3Path);
            waveformView.setPlaying(processorRef.isAuditionPlaying());

            refreshHistoryStrip();
            historyStrip.setActiveVideoId(status.record.videoId);

            if (status.statusMessage == "BPM updated")
            {
                currentStatusText = "BPM updated (" + yt2mp3::ui::formatBpmDetailed(status.record.bpm) + ")";
            }
            else if (status.elapsedMs < 1000.0)
            {
                currentStatusText = juce::String::formatted("Ready (%d ms)",
                                                            static_cast<int>(std::llround(std::max(0.0, status.elapsedMs))));
            }
            else
            {
                currentStatusText = juce::String::formatted("Ready (%.1f s)", status.elapsedMs / 1000.0);
            }
            break;
        }

        case yt2mp3::PipelineStage::Cancelled:
        {
            setBusyUiState(false);
            activeDownloadCleared = false;
            waveformView.setPlaceholderMessage(
                juce::String(juce::CharPointer_UTF8("Download cancelled \xe2\x80\x94 paste a YouTube URL to fetch")));
            currentStatusText = "Cancelled";
            break;
        }

        case yt2mp3::PipelineStage::Error:
        {
            setBusyUiState(false);
            activeDownloadCleared = false;
            const juce::String errMsg = status.errorMessage.empty()
                                            ? juce::String(status.statusMessage)
                                            : juce::String(status.errorMessage);
            waveformView.setPlaceholderMessage(errMsg.isNotEmpty() ? errMsg : "Pipeline error");
            currentStatusText = status.statusMessage.empty() ? errMsg : juce::String(status.statusMessage);
            break;
        }
    }

    updateTransportControls();
    if (!statusPillBounds.isEmpty())
        repaint(statusPillBounds);
}

void YT2MP3PluginEditor::refreshHistoryStrip()
{
    historyStrip.setTracks(processorRef.getPipelineController().getRecentTracks());
    historyStrip.setActiveVideoId(currentLoadedVideoId);
}

void YT2MP3PluginEditor::updateTransportControls()
{
    const bool loaded = processorRef.hasLoadedAudio();
    const bool playing = processorRef.isAuditionPlaying();

    playPauseButton.setEnabled(loaded);
    stopButton.setEnabled(loaded);
    playPauseButton.setButtonText(playing ? "Pause" : "Play");
    playPauseButton.getProperties().set("yt2mp3_accent", playing ? "orange" : "");
    playPauseButton.repaint();
}

void YT2MP3PluginEditor::setBusyUiState(bool isBusy)
{
    urlInputBar.setBusy(isBusy);
    metadataBar.setBusy(isBusy);
    historyStrip.setBusy(isBusy);
}
