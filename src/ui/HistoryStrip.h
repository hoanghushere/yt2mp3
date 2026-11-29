#pragma once

#include "core/TrackRecord.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace yt2mp3::ui
{

/**
 * Horizontal strip of up to 10 recently cached TrackRecord chips.
 * Supports one-click instant reload (< 30 ms) and direct zero-copy drag to Ableton.
 */
class HistoryStrip final : public juce::Component
{
public:
    HistoryStrip();
    ~HistoryStrip() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void setTracks(std::vector<yt2mp3::TrackRecord> tracks);
    void setActiveVideoId(const std::string& videoId);
    void setBusy(bool isBusy);

    std::function<void(const yt2mp3::TrackRecord& record)> onTrackSelected;

private:
    class TrackChip final : public juce::Component,
                            public juce::SettableTooltipClient
    {
    public:
        TrackChip(yt2mp3::TrackRecord rec,
                  std::function<void(const yt2mp3::TrackRecord&)> onSelect);

        void setActive(bool active);
        void setInteractionEnabled(bool enabled);
        int getPreferredWidth() const;

        void paint(juce::Graphics& g) override;
        void mouseEnter(const juce::MouseEvent& event) override;
        void mouseExit(const juce::MouseEvent& event) override;
        void mouseDown(const juce::MouseEvent& event) override;
        void mouseDrag(const juce::MouseEvent& event) override;
        void mouseUp(const juce::MouseEvent& event) override;
        void mouseWheelMove(const juce::MouseEvent& event,
                            const juce::MouseWheelDetails& wheel) override;

    private:
        juce::String buildLabelText() const;

        yt2mp3::TrackRecord record;
        std::function<void(const yt2mp3::TrackRecord&)> selectCallback;
        bool activeState = false;
        bool interactionEnabled = true;
        bool hovered = false;
        bool dragTriggered = false;
    };

    void rebuildChips();
    void layoutChips();

    class HorizontalViewport final : public juce::Viewport
    {
    public:
        void mouseWheelMove(const juce::MouseEvent& event,
                            const juce::MouseWheelDetails& wheel) override;
    };

    juce::Component chipContainer;
    HorizontalViewport viewport;
    std::vector<std::unique_ptr<TrackChip>> chips;
    std::vector<yt2mp3::TrackRecord> recentTracks;
    std::string activeVideoId;
    bool busyState = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(HistoryStrip)
};

} // namespace yt2mp3::ui
