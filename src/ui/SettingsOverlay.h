#pragma once

#include "core/TrackRecord.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace yt2mp3::ui
{

struct AutoDetectResult
{
    yt2mp3::AppSettings settings;
    juce::String diagnosticMessage;
};

/**
 * In-editor modal settings overlay for selecting Cache folder, opening it in
 * Finder/Explorer, configuring yt-dlp / ffmpeg paths, and Auto-Detecting binaries.
 */
class SettingsOverlay final : public juce::Component
{
public:
    SettingsOverlay();
    ~SettingsOverlay() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& event) override;
    bool keyPressed(const juce::KeyPress& key) override;

    void openWithSettings(const yt2mp3::AppSettings& settings);
    void closeOverlay();

    std::function<void(const yt2mp3::AppSettings& newSettings)> onSettingsSaved;
    std::function<AutoDetectResult()> onAutoDetectRequested;

private:
    void browseDirectory();
    void browseExecutable(juce::TextEditor& targetEditor, const juce::String& title);
    void revealCacheFolder();
    void saveAndClose();

    juce::Rectangle<int> dialogBounds;

    juce::Label headerLabel;
    juce::TextButton closeButton { juce::String(juce::CharPointer_UTF8("\xc3\x97")) };

    juce::Label cacheDirLabel;
    juce::TextEditor cacheDirEditor;
    juce::TextButton cacheBrowseButton { "Browse..." };
    juce::TextButton cacheRevealButton { "Open" };

    juce::Label ytdlpLabel;
    juce::TextEditor ytdlpEditor;
    juce::TextButton ytdlpBrowseButton { "Browse..." };

    juce::Label ffmpegLabel;
    juce::TextEditor ffmpegEditor;
    juce::TextButton ffmpegBrowseButton { "Browse..." };

    juce::Label diagnosticLabel;

    juce::TextButton autoDetectButton { "Auto-Detect" };
    juce::TextButton cancelButton { "Cancel" };
    juce::TextButton saveButton { "Save" };

    std::unique_ptr<juce::FileChooser> activeFileChooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SettingsOverlay)
};

} // namespace yt2mp3::ui
