#include "ui/HistoryStrip.h"
#include "ui/LookAndFeel.h"

#include <algorithm>
#include <cmath>

namespace yt2mp3::ui
{

//==============================================================================
// HistoryStrip::HorizontalViewport
//==============================================================================
void HistoryStrip::HorizontalViewport::mouseWheelMove(const juce::MouseEvent& event,
                                                      const juce::MouseWheelDetails& wheel)
{
    juce::MouseWheelDetails adjusted = wheel;
    if (std::abs(adjusted.deltaX) < std::abs(adjusted.deltaY))
        adjusted.deltaX = adjusted.deltaY;
    adjusted.deltaY = 0.0f;

    juce::Viewport::mouseWheelMove(event, adjusted);
}

//==============================================================================
// HistoryStrip::TrackChip
//==============================================================================
HistoryStrip::TrackChip::TrackChip(yt2mp3::TrackRecord rec,
                                   std::function<void(const yt2mp3::TrackRecord&)> onSelect)
    : record(std::move(rec)),
      selectCallback(std::move(onSelect))
{
    setRepaintsOnMouseActivity(true);
    setMouseCursor(juce::MouseCursor::PointingHandCursor);

    const juce::String bullet(juce::CharPointer_UTF8(" \xe2\x80\xa2 "));
    juce::String tip = juce::String::fromUTF8(record.title.empty() ? record.videoId.data() : record.title.data(),
                                              static_cast<int>(record.title.empty() ? record.videoId.size() : record.title.size()));
    if (record.bpm > 0.0)
        tip += bullet + formatBpmCompact(record.bpm) + " BPM";
    if (!record.keyCamelot.empty())
        tip += bullet + juce::String::fromUTF8(record.keyCamelot.data(), static_cast<int>(record.keyCamelot.size()));
    if (!record.keyStandard.empty() && record.keyStandard != "Unknown")
        tip += " (" + juce::String::fromUTF8(record.keyStandard.data(), static_cast<int>(record.keyStandard.size())) + ")";
    tip += "\nClick to load" + bullet + "Drag to Ableton";
    setTooltip(tip);
}

void HistoryStrip::TrackChip::setActive(bool active)
{
    if (activeState != active)
    {
        activeState = active;
        repaint();
    }
}

void HistoryStrip::TrackChip::setInteractionEnabled(bool enabled)
{
    interactionEnabled = enabled;
    setMouseCursor(interactionEnabled ? juce::MouseCursor::PointingHandCursor
                                      : juce::MouseCursor::NormalCursor);
    repaint();
}

int HistoryStrip::TrackChip::getPreferredWidth() const
{
    const auto text = buildLabelText();
    const juce::Font font(makeFontOptions(11.5f, activeState));
    juce::GlyphArrangement glyphs;
    glyphs.addLineOfText(font, text, 0.0f, 0.0f);
    const int textW = static_cast<int>(std::ceil(glyphs.getBoundingBox(0, -1, true).getWidth()));
    return std::clamp(textW + 24, 118, 224);
}

juce::String HistoryStrip::TrackChip::buildLabelText() const
{
    juce::String title = record.title.empty() ? juce::String(record.videoId) : juce::String(record.title);
    if (title.length() > 22)
        title = title.substring(0, 21).trimEnd() + juce::String(juce::CharPointer_UTF8("\xe2\x80\xa6"));

    juce::String label = title;
    if (record.bpm > 0.0)
        label += " " + juce::String(juce::CharPointer_UTF8("\xe2\x80\xa2")) + " " + formatBpmCompact(record.bpm) + " BPM";
    if (!record.keyCamelot.empty())
        label += " " + juce::String(juce::CharPointer_UTF8("\xe2\x80\xa2")) + " " + juce::String(record.keyCamelot);
    else if (!record.keyStandard.empty() && record.keyStandard != "Unknown")
        label += " " + juce::String(juce::CharPointer_UTF8("\xe2\x80\xa2")) + " " + juce::String(record.keyStandard);

    return label;
}

void HistoryStrip::TrackChip::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
    juce::Colour bg = Theme::colour(Theme::kSurfaceElevated);
    juce::Colour border = Theme::colour(Theme::kBorderSubtle);
    juce::Colour textCol = Theme::colour(Theme::kTextPrimary);

    if (!interactionEnabled)
    {
        bg = bg.withAlpha(0.5f);
        textCol = Theme::colour(Theme::kTextMuted);
    }
    else if (hovered)
    {
        bg = Theme::colour(Theme::kControlHover);
        border = activeState ? Theme::colour(Theme::kAccentOrange) : Theme::colour(Theme::kBorder);
    }
    else if (activeState)
    {
        bg = Theme::colour(Theme::kSurfaceElevated).interpolatedWith(Theme::colour(Theme::kAccentOrange), 0.12f);
        border = Theme::colour(Theme::kAccentOrange);
    }

    g.setColour(bg);
    g.fillRoundedRectangle(bounds, 4.0f);
    g.setColour(border);
    g.drawRoundedRectangle(bounds, 4.0f, 1.0f);

    if (activeState)
    {
        g.setColour(Theme::colour(Theme::kAccentOrange));
        g.fillEllipse(bounds.getX() + 6.0f, bounds.getCentreY() - 2.5f, 5.0f, 5.0f);
    }

    const auto textArea = getLocalBounds().reduced(activeState ? 14 : 8, 2).withTrimmedLeft(activeState ? 2 : 0);
    g.setColour(textCol);
    g.setFont(makeFontOptions(11.5f, activeState));
    g.drawFittedText(buildLabelText(), textArea, juce::Justification::centredLeft, 1, 0.85f);
}

void HistoryStrip::TrackChip::mouseEnter(const juce::MouseEvent& event)
{
    juce::ignoreUnused(event);
    hovered = true;
    repaint();
}

void HistoryStrip::TrackChip::mouseExit(const juce::MouseEvent& event)
{
    juce::ignoreUnused(event);
    hovered = false;
    repaint();
}

void HistoryStrip::TrackChip::mouseDown(const juce::MouseEvent& event)
{
    juce::ignoreUnused(event);
    dragTriggered = false;
}

void HistoryStrip::TrackChip::mouseDrag(const juce::MouseEvent& event)
{
    if (!interactionEnabled || dragTriggered || event.getDistanceFromDragStart() < 5)
        return;

    if (!isFinalizedAudioFile(record.mp3Path))
        return;

    dragTriggered = true;
    juce::Component::SafePointer<TrackChip> safeThis(this);
    const bool started = juce::DragAndDropContainer::performExternalDragDropOfFiles(
        { juce::String::fromUTF8(record.mp3Path.data(), static_cast<int>(record.mp3Path.size())) },
        false,
        this,
        [safeThis]()
        {
            if (safeThis != nullptr)
            {
                safeThis->hovered = false;
                safeThis->dragTriggered = false;
                safeThis->repaint();
            }
        });
    if (!started)
        dragTriggered = false;
}

void HistoryStrip::TrackChip::mouseUp(const juce::MouseEvent& event)
{
    if (!interactionEnabled)
    {
        dragTriggered = false;
        return;
    }

    const bool wasDragged = dragTriggered;
    dragTriggered = false;
    if (!wasDragged && getLocalBounds().contains(event.getPosition()) && selectCallback)
        selectCallback(record);
}

void HistoryStrip::TrackChip::mouseWheelMove(const juce::MouseEvent& event,
                                             const juce::MouseWheelDetails& wheel)
{
    if (auto* parent = getParentComponent())
        parent->mouseWheelMove(event.getEventRelativeTo(parent), wheel);
}

//==============================================================================
// HistoryStrip
//==============================================================================
HistoryStrip::HistoryStrip()
{
    viewport.setViewedComponent(&chipContainer, false);
    viewport.setScrollBarsShown(false, true, false, false);
    viewport.setScrollBarThickness(4);
    addAndMakeVisible(viewport);
}

HistoryStrip::~HistoryStrip()
{
    viewport.setViewedComponent(nullptr, false);
    chips.clear();
}

void HistoryStrip::paint(juce::Graphics& g)
{
    const auto card = getLocalBounds().toFloat().reduced(0.5f);
    g.setColour(Theme::colour(Theme::kSurface));
    g.fillRoundedRectangle(card, 5.0f);
    g.setColour(Theme::colour(Theme::kBorderSubtle));
    g.drawRoundedRectangle(card, 5.0f, 1.0f);

    const auto labelArea = getLocalBounds().reduced(8, 0).withWidth(48);
    g.setColour(Theme::colour(Theme::kTextSecondary));
    g.setFont(makeFontOptions(11.5f, true));
    g.drawText("Recent:", labelArea, juce::Justification::centredLeft, false);

    if (recentTracks.empty())
    {
        const auto emptyArea = getLocalBounds().withTrimmedLeft(60).reduced(6, 0);
        g.setColour(Theme::colour(Theme::kTextMuted));
        g.setFont(makeFontOptions(11.5f));
        g.drawText("No cached tracks yet", emptyArea, juce::Justification::centredLeft, false);
    }
}

void HistoryStrip::resized()
{
    auto area = getLocalBounds().reduced(6, 3);
    area.removeFromLeft(52);
    viewport.setBounds(area);
    layoutChips();
}

void HistoryStrip::setTracks(std::vector<yt2mp3::TrackRecord> tracks)
{
    if (tracks.size() > yt2mp3::kMaxHistoryItems)
        tracks.resize(yt2mp3::kMaxHistoryItems);

    recentTracks = std::move(tracks);
    rebuildChips();
    repaint();
}

void HistoryStrip::setActiveVideoId(const std::string& videoId)
{
    activeVideoId = videoId;
    for (std::size_t i = 0; i < chips.size() && i < recentTracks.size(); ++i)
        chips[i]->setActive(!activeVideoId.empty() && recentTracks[i].videoId == activeVideoId);
}

void HistoryStrip::setBusy(bool isBusy)
{
    busyState = isBusy;
    for (auto& chip : chips)
        chip->setInteractionEnabled(!busyState);
}

void HistoryStrip::rebuildChips()
{
    chipContainer.removeAllChildren();
    chips.clear();
    chips.reserve(recentTracks.size());

    for (const auto& rec : recentTracks)
    {
        auto chip = std::make_unique<TrackChip>(
            rec,
            [this](const yt2mp3::TrackRecord& selected)
            {
                if (!busyState && onTrackSelected)
                    onTrackSelected(selected);
            });
        chip->setActive(!activeVideoId.empty() && rec.videoId == activeVideoId);
        chip->setInteractionEnabled(!busyState);
        chipContainer.addAndMakeVisible(*chip);
        chips.push_back(std::move(chip));
    }

    layoutChips();
}

void HistoryStrip::layoutChips()
{
    const int vpHeight = std::max(20, viewport.getHeight());
    const int chipHeight = std::max(18, vpHeight - 4);
    const int gap = 6;
    int x = 0;

    for (auto& chip : chips)
    {
        const int w = chip->getPreferredWidth();
        chip->setBounds(x, (vpHeight - chipHeight) / 2, w, chipHeight);
        x += w + gap;
    }

    const int totalW = std::max(viewport.getWidth(), (x > 0 ? x - gap : 0));
    chipContainer.setSize(totalW, vpHeight);
}

} // namespace yt2mp3::ui
