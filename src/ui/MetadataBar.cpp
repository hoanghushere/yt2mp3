#include "ui/MetadataBar.h"
#include "ui/LookAndFeel.h"

#include <algorithm>

namespace yt2mp3::ui
{

//==============================================================================
// MetadataBar::DragHandle
//==============================================================================
MetadataBar::DragHandle::DragHandle()
{
    setRepaintsOnMouseActivity(true);
}

void MetadataBar::DragHandle::setAudioFilePath(const juce::String& filePath, bool active)
{
    mp3FilePath = filePath;
    activeState = active && isFinalizedAudioFile(filePath.toStdString());
    setMouseCursor(activeState ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

void MetadataBar::DragHandle::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
    const float corner = 4.0f;

    juce::Colour bg = Theme::colour(Theme::kSurfaceElevated);
    juce::Colour border = Theme::colour(Theme::kBorder);
    juce::Colour textCol = Theme::colour(Theme::kTextPrimary);
    juce::Colour gripCol = Theme::colour(Theme::kAccentOrange);

    if (!activeState)
    {
        bg = Theme::colour(Theme::kSurfaceElevated).withAlpha(0.45f);
        border = Theme::colour(Theme::kBorderSubtle);
        textCol = Theme::colour(Theme::kTextMuted);
        gripCol = Theme::colour(Theme::kTextMuted);
    }
    else if (dragging)
    {
        bg = Theme::colour(Theme::kAccentOrangeDown);
        border = Theme::colour(Theme::kAccentOrangeHover);
        textCol = Theme::colour(Theme::kTextOnAccent);
        gripCol = Theme::colour(Theme::kTextOnAccent);
    }
    else if (hovered)
    {
        bg = Theme::colour(Theme::kAccentOrange);
        border = Theme::colour(Theme::kAccentOrangeHover);
        textCol = Theme::colour(Theme::kTextOnAccent);
        gripCol = Theme::colour(Theme::kTextOnAccent);
    }
    else
    {
        border = Theme::colour(Theme::kAccentOrange).withAlpha(0.75f);
    }

    g.setColour(bg);
    g.fillRoundedRectangle(bounds, corner);

    g.setColour(border);
    g.drawRoundedRectangle(bounds, corner, 1.0f);

    const auto inner = getLocalBounds().reduced(8, 2);
    const auto gripArea = inner.withWidth(12).toFloat();
    AbletonLookAndFeel::drawDragGripIcon(g, gripArea, gripCol);

    g.setColour(textCol);
    g.setFont(makeFontOptions(11.5f, true));
    g.drawFittedText("DRAG TO ABLETON",
                     inner.withTrimmedLeft(16),
                     juce::Justification::centred,
                     1,
                     0.85f);
}

void MetadataBar::DragHandle::mouseEnter(const juce::MouseEvent& event)
{
    juce::ignoreUnused(event);
    hovered = true;
    repaint();
}

void MetadataBar::DragHandle::mouseExit(const juce::MouseEvent& event)
{
    juce::ignoreUnused(event);
    hovered = false;
    dragging = false;
    repaint();
}

void MetadataBar::DragHandle::mouseDown(const juce::MouseEvent& event)
{
    juce::ignoreUnused(event);
    dragTriggered = false;
    dragging = activeState;
    repaint();
}

void MetadataBar::DragHandle::mouseDrag(const juce::MouseEvent& event)
{
    if (!activeState || dragTriggered)
        return;

    if (event.getDistanceFromDragStart() < 4)
        return;

    if (!isFinalizedAudioFile(mp3FilePath.toStdString()))
    {
        activeState = false;
        repaint();
        return;
    }

    dragTriggered = true;
    juce::Component::SafePointer<DragHandle> safeThis(this);
    const bool started = juce::DragAndDropContainer::performExternalDragDropOfFiles(
        { mp3FilePath },
        false,
        this,
        [safeThis]()
        {
            if (safeThis != nullptr)
            {
                safeThis->dragging = false;
                safeThis->dragTriggered = false;
                safeThis->repaint();
            }
        });
    if (!started)
    {
        dragging = false;
        dragTriggered = false;
        repaint();
    }
}

void MetadataBar::DragHandle::mouseUp(const juce::MouseEvent& event)
{
    juce::ignoreUnused(event);
    dragging = false;
    dragTriggered = false;
    repaint();
}

//==============================================================================
// MetadataBar
//==============================================================================
MetadataBar::MetadataBar()
    : halveBpmButton(juce::String(juce::CharPointer_UTF8("\xc3\xb7" "2"))),
      doubleBpmButton(juce::String(juce::CharPointer_UTF8("\xc3\x97" "2")))
{
    titleLabel.setFont(makeFontOptions(13.5f, true));
    titleLabel.setColour(juce::Label::textColourId, Theme::colour(Theme::kTextMuted));
    titleLabel.setJustificationType(juce::Justification::centredLeft);
    titleLabel.setMinimumHorizontalScale(0.75f);
    addAndMakeVisible(titleLabel);

    durationLabel.setFont(makeMonoFontOptions(12.0f, true));
    durationLabel.setColour(juce::Label::textColourId, Theme::colour(Theme::kTextSecondary));
    durationLabel.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(durationLabel);

    halveBpmButton.setTooltip("Halve detected BPM and rename MP3");
    halveBpmButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    halveBpmButton.onClick = [this]
    {
        if (onBpmHalveRequested)
            onBpmHalveRequested();
    };
    addAndMakeVisible(halveBpmButton);

    doubleBpmButton.setTooltip("Double detected BPM and rename MP3");
    doubleBpmButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    doubleBpmButton.onClick = [this]
    {
        if (onBpmDoubleRequested)
            onBpmDoubleRequested();
    };
    addAndMakeVisible(doubleBpmButton);

    addAndMakeVisible(dragHandle);
    updateDisplayedMetadata();
}

void MetadataBar::paint(juce::Graphics& g)
{
    const auto card = getLocalBounds().toFloat().reduced(0.5f);
    g.setColour(Theme::colour(Theme::kSurface));
    g.fillRoundedRectangle(card, 5.0f);
    g.setColour(Theme::colour(Theme::kBorderSubtle));
    g.drawRoundedRectangle(card, 5.0f, 1.0f);

    // BPM badge
    if (!bpmCapsuleBounds.isEmpty())
    {
        const auto bpmRect = bpmCapsuleBounds.toFloat().reduced(0.5f);
        g.setColour(Theme::colour(Theme::kBackgroundDeep));
        g.fillRoundedRectangle(bpmRect, 4.0f);
        g.setColour(Theme::colour(Theme::kBorderSubtle));
        g.drawRoundedRectangle(bpmRect, 4.0f, 1.0f);

        const int textW = std::max(0, bpmCapsuleBounds.getWidth() - 68);
        const auto textArea = bpmCapsuleBounds.withWidth(textW).reduced(8, 0);

        g.setFont(makeFontOptions(11.5f, true));
        g.setColour(Theme::colour(Theme::kTextSecondary));
        g.drawText("BPM:", textArea.withWidth(32), juce::Justification::centredLeft, false);

        const bool hasBpm = currentRecord.bpm > 0.0;
        g.setFont(makeMonoFontOptions(12.5f, true));
        g.setColour(hasBpm ? Theme::colour(Theme::kAccentOrange) : Theme::colour(Theme::kTextMuted));
        g.drawText(formatBpmDetailed(currentRecord.bpm),
                   textArea.withTrimmedLeft(34),
                   juce::Justification::centredLeft,
                   false);
    }

    // KEY badge
    if (!keyCapsuleBounds.isEmpty())
    {
        const auto keyRect = keyCapsuleBounds.toFloat().reduced(0.5f);
        g.setColour(Theme::colour(Theme::kBackgroundDeep));
        g.fillRoundedRectangle(keyRect, 4.0f);
        g.setColour(Theme::colour(Theme::kBorderSubtle));
        g.drawRoundedRectangle(keyRect, 4.0f, 1.0f);

        const auto textArea = keyCapsuleBounds.reduced(8, 0);
        g.setFont(makeFontOptions(11.5f, true));
        g.setColour(Theme::colour(Theme::kTextSecondary));
        g.drawText("KEY:", textArea.withWidth(30), juce::Justification::centredLeft, false);

        const bool hasKey = !currentRecord.keyStandard.empty() && currentRecord.keyStandard != "Unknown";
        const auto keyArea = textArea.withTrimmedLeft(32);

        if (hasKey)
        {
            juce::String keyDisplay(currentRecord.keyStandard);
            if (!currentRecord.keyCamelot.empty())
                keyDisplay += " (" + juce::String(currentRecord.keyCamelot) + ")";

            g.setFont(makeFontOptions(12.5f, true));
            g.setColour(Theme::colour(Theme::kAccentCyan));
            g.drawFittedText(keyDisplay, keyArea, juce::Justification::centredLeft, 1, 0.85f);
        }
        else
        {
            g.setFont(makeMonoFontOptions(12.5f, true));
            g.setColour(Theme::colour(Theme::kTextMuted));
            g.drawText("--", keyArea, juce::Justification::centredLeft, false);
        }
    }
}

void MetadataBar::resized()
{
    auto area = getLocalBounds().reduced(8, 6);
    const int topRowH = 20;
    const int gapY = 4;

    auto topRow = area.removeFromTop(topRowH);
    durationLabel.setBounds(topRow.removeFromRight(58));
    topRow.removeFromRight(6);
    titleLabel.setBounds(topRow);

    area.removeFromTop(gapY);
    auto bottomRow = area;

    const int gapX = 8;
    const int dragW = std::min(bottomRow.getWidth(), std::clamp(bottomRow.getWidth() / 3, 152, 184));
    dragHandle.setBounds(bottomRow.removeFromRight(dragW));
    bottomRow.removeFromRight(gapX);

    const int bpmW = 166;
    bpmCapsuleBounds = bottomRow.removeFromLeft(std::min(bpmW, bottomRow.getWidth()));

    // Position ÷2 and ×2 inside the right side of bpmCapsuleBounds
    auto bpmButtonArea = bpmCapsuleBounds.reduced(4, 3);
    doubleBpmButton.setBounds(bpmButtonArea.removeFromRight(28));
    bpmButtonArea.removeFromRight(3);
    halveBpmButton.setBounds(bpmButtonArea.removeFromRight(28));

    bottomRow.removeFromLeft(gapX);
    keyCapsuleBounds = bottomRow.withWidth(std::min(132, std::max(84, bottomRow.getWidth())));
}

void MetadataBar::setTrackRecord(const yt2mp3::TrackRecord& record)
{
    currentRecord = record;
    pendingTitleText.clear();
    updateDisplayedMetadata();
}

void MetadataBar::setPendingTitle(const juce::String& title)
{
    if (title.isEmpty())
        return;

    pendingTitleText = title;
    if (currentRecord.title.empty())
    {
        titleLabel.setText(pendingTitleText, juce::dontSendNotification);
        titleLabel.setColour(juce::Label::textColourId, Theme::colour(Theme::kTextPrimary));
    }
}

void MetadataBar::setBusy(bool isBusy)
{
    busyState = isBusy;
    updateDisplayedMetadata();
}

void MetadataBar::clearTrack()
{
    currentRecord = {};
    pendingTitleText.clear();
    updateDisplayedMetadata();
}

void MetadataBar::updateDisplayedMetadata()
{
    juce::String titleToShow;
    if (!currentRecord.title.empty())
        titleToShow = juce::String(currentRecord.title);
    else if (pendingTitleText.isNotEmpty())
        titleToShow = pendingTitleText;

    if (titleToShow.isNotEmpty())
    {
        titleLabel.setText(titleToShow, juce::dontSendNotification);
        titleLabel.setColour(juce::Label::textColourId, Theme::colour(Theme::kTextPrimary));
        titleLabel.setTooltip(titleToShow);
    }
    else
    {
        titleLabel.setText(juce::String(juce::CharPointer_UTF8("No track loaded \xe2\x80\x94 paste a YouTube URL to begin")),
                           juce::dontSendNotification);
        titleLabel.setColour(juce::Label::textColourId, Theme::colour(Theme::kTextMuted));
        titleLabel.setTooltip({});
    }

    durationLabel.setText(formatDurationMmSs(currentRecord.durationSeconds), juce::dontSendNotification);

    const bool canAdjustBpm = !busyState && currentRecord.isValid() && currentRecord.bpm > 0.0;
    halveBpmButton.setEnabled(canAdjustBpm);
    doubleBpmButton.setEnabled(canAdjustBpm);

    const bool canDrag = !busyState && isFinalizedAudioFile(currentRecord.mp3Path);
    dragHandle.setAudioFilePath(juce::String(currentRecord.mp3Path), canDrag);

    repaint();
}

} // namespace yt2mp3::ui
