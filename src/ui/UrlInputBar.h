#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace yt2mp3::ui
{

/**
 * Top bar featuring the YT2MP3 badge, YouTube URL input field (Enter submits),
 * Paste button, Fetch/Cancel toggle button, and Settings gear button.
 */
class UrlInputBar final : public juce::Component
{
public:
    UrlInputBar();
    ~UrlInputBar() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void setUrlText(const juce::String& url, bool sendNotification = false);
    juce::String getUrlText() const;

    void setBusy(bool isBusy);
    bool isBusy() const noexcept { return busyState; }

    void focusUrlInput();

    std::function<void(const juce::String& url)> onFetchRequested;
    std::function<void()> onCancelRequested;
    std::function<void()> onSettingsRequested;

private:
    class SettingsGearButton final : public juce::Button
    {
    public:
        SettingsGearButton();
        void paintButton(juce::Graphics& g,
                         bool shouldDrawButtonAsHighlighted,
                         bool shouldDrawButtonAsDown) override;
    };

    void triggerFetchOrCancel();

    juce::Rectangle<int> brandBadgeBounds;
    juce::TextEditor urlEditor;
    juce::TextButton pasteButton { "Paste" };
    juce::TextButton actionButton { "Fetch" };
    SettingsGearButton settingsButton;

    bool busyState = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(UrlInputBar)
};

} // namespace yt2mp3::ui
