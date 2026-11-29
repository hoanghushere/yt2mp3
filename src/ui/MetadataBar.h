#pragma once

#include "core/TrackRecord.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace yt2mp3::ui
{

/**
 * Displays track title, MM:SS duration, BPM badge with ÷2 / ×2 multipliers,
 * Key badge (Standard + Camelot), and Zero-Copy Drag Handle to Ableton Live.
 */
class MetadataBar final : public juce::Component
{
public:
    MetadataBar();
    ~MetadataBar() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void setTrackRecord(const yt2mp3::TrackRecord& record);
    void setPendingTitle(const juce::String& title);
    void setBusy(bool isBusy);
    void clearTrack();

    const yt2mp3::TrackRecord& getTrackRecord() const noexcept { return currentRecord; }

    std::function<void()> onBpmHalveRequested;
    std::function<void()> onBpmDoubleRequested;

private:
    class DragHandle final : public juce::Component
    {
    public:
        DragHandle();

        void setAudioFilePath(const juce::String& filePath, bool active);
        bool isDragActive() const noexcept { return activeState; }

        void paint(juce::Graphics& g) override;
        void mouseEnter(const juce::MouseEvent& event) override;
        void mouseExit(const juce::MouseEvent& event) override;
        void mouseDown(const juce::MouseEvent& event) override;
        void mouseDrag(const juce::MouseEvent& event) override;
        void mouseUp(const juce::MouseEvent& event) override;

    private:
        juce::String mp3FilePath;
        bool activeState = false;
        bool hovered = false;
        bool dragging = false;
        bool dragTriggered = false;
    };

    void updateDisplayedMetadata();

    yt2mp3::TrackRecord currentRecord;
    juce::String pendingTitleText;
    bool busyState = false;

    juce::Label titleLabel;
    juce::Label durationLabel;
    juce::TextButton halveBpmButton;
    juce::TextButton doubleBpmButton;
    DragHandle dragHandle;

    juce::Rectangle<int> bpmCapsuleBounds;
    juce::Rectangle<int> keyCapsuleBounds;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MetadataBar)
};

} // namespace yt2mp3::ui
