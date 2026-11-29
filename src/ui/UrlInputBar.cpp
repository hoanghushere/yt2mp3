#include "ui/UrlInputBar.h"
#include "ui/LookAndFeel.h"

namespace yt2mp3::ui
{

UrlInputBar::SettingsGearButton::SettingsGearButton()
    : juce::Button("Settings")
{
    setTooltip("Settings (Cache folder, yt-dlp & ffmpeg paths)");
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void UrlInputBar::SettingsGearButton::paintButton(juce::Graphics& g,
                                                  bool shouldDrawButtonAsHighlighted,
                                                  bool shouldDrawButtonAsDown)
{
    const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
    juce::Colour bg = Theme::colour(Theme::kSurfaceElevated);
    if (shouldDrawButtonAsDown)
        bg = Theme::colour(Theme::kControlPressed);
    else if (shouldDrawButtonAsHighlighted)
        bg = Theme::colour(Theme::kControlHover);

    g.setColour(bg);
    g.fillRoundedRectangle(bounds, 4.0f);

    g.setColour(Theme::colour(Theme::kBorder));
    g.drawRoundedRectangle(bounds, 4.0f, 1.0f);

    const auto iconColour = shouldDrawButtonAsHighlighted
                                ? Theme::colour(Theme::kTextPrimary)
                                : Theme::colour(Theme::kTextSecondary);
    AbletonLookAndFeel::drawGearIcon(g, bounds.reduced(6.5f), iconColour);
}

UrlInputBar::UrlInputBar()
{
    urlEditor.setMultiLine(false);
    urlEditor.setReturnKeyStartsNewLine(false);
    urlEditor.setScrollbarsShown(false);
    urlEditor.setSelectAllWhenFocused(true);
    urlEditor.setFont(makeFontOptions(12.5f));
    urlEditor.setJustification(juce::Justification::centredLeft);
    urlEditor.setIndents(8, 0);
    urlEditor.setTextToShowWhenEmpty("Paste YouTube / YouTube Music / Shorts URL...",
                                     Theme::colour(Theme::kTextMuted));
    urlEditor.onReturnKey = [this]
    {
        if (!busyState && onFetchRequested)
            onFetchRequested(getUrlText());
    };
    addAndMakeVisible(urlEditor);

    pasteButton.setTooltip("Paste URL from clipboard");
    pasteButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    pasteButton.onClick = [this]
    {
        const auto clip = juce::SystemClipboard::getTextFromClipboard().trim();
        if (clip.isNotEmpty())
        {
            urlEditor.setText(clip, juce::dontSendNotification);
            urlEditor.grabKeyboardFocus();
            urlEditor.moveCaretToEnd();
        }
    };
    addAndMakeVisible(pasteButton);

    actionButton.setTooltip("Download, transcode MP3 & analyze BPM/Key");
    actionButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    actionButton.getProperties().set("yt2mp3_accent", "orange");
    actionButton.getProperties().set("yt2mp3_bold", true);
    actionButton.onClick = [this] { triggerFetchOrCancel(); };
    addAndMakeVisible(actionButton);

    settingsButton.onClick = [this]
    {
        if (onSettingsRequested)
            onSettingsRequested();
    };
    addAndMakeVisible(settingsButton);
}

void UrlInputBar::paint(juce::Graphics& g)
{
    if (brandBadgeBounds.isEmpty())
        return;

    const auto badge = brandBadgeBounds.toFloat().reduced(0.5f);
    g.setColour(Theme::colour(Theme::kSurface));
    g.fillRoundedRectangle(badge, 4.0f);

    g.setColour(Theme::colour(Theme::kBorderSubtle));
    g.drawRoundedRectangle(badge, 4.0f, 1.0f);

    // Subtle Ableton orange accent bar on the left edge of the badge
    g.setColour(Theme::colour(Theme::kAccentOrange));
    g.fillRoundedRectangle(badge.getX() + 4.0f, badge.getY() + 6.0f, 3.0f, badge.getHeight() - 12.0f, 1.5f);

    g.setColour(Theme::colour(Theme::kTextPrimary));
    g.setFont(makeFontOptions(12.5f, true));
    g.drawText("YT2MP3",
               brandBadgeBounds.withTrimmedLeft(9).withTrimmedRight(3),
               juce::Justification::centred,
               false);
}

void UrlInputBar::resized()
{
    auto area = getLocalBounds();
    const int h = area.getHeight();
    const int gap = 6;

    brandBadgeBounds = area.removeFromLeft(68);
    area.removeFromLeft(gap);

    settingsButton.setBounds(area.removeFromRight(h));
    area.removeFromRight(gap);

    actionButton.setBounds(area.removeFromRight(68));
    area.removeFromRight(gap);

    pasteButton.setBounds(area.removeFromRight(54));
    area.removeFromRight(gap);

    urlEditor.setBounds(area);
}

void UrlInputBar::setUrlText(const juce::String& url, bool sendNotification)
{
    urlEditor.setText(url, sendNotification ? juce::sendNotification : juce::dontSendNotification);
}

juce::String UrlInputBar::getUrlText() const
{
    return urlEditor.getText().trim();
}

void UrlInputBar::setBusy(bool isBusy)
{
    if (busyState == isBusy)
        return;

    busyState = isBusy;
    if (busyState)
    {
        actionButton.setButtonText("Cancel");
        actionButton.setTooltip("Cancel active download & clean up temp files");
        actionButton.getProperties().set("yt2mp3_accent", "danger");
        pasteButton.setEnabled(false);
        urlEditor.setReadOnly(true);
    }
    else
    {
        actionButton.setButtonText("Fetch");
        actionButton.setTooltip("Download, transcode MP3 & analyze BPM/Key");
        actionButton.getProperties().set("yt2mp3_accent", "orange");
        pasteButton.setEnabled(true);
        urlEditor.setReadOnly(false);
    }

    actionButton.repaint();
}

void UrlInputBar::focusUrlInput()
{
    urlEditor.grabKeyboardFocus();
}

void UrlInputBar::triggerFetchOrCancel()
{
    if (busyState)
    {
        if (onCancelRequested)
            onCancelRequested();
    }
    else
    {
        if (onFetchRequested)
            onFetchRequested(getUrlText());
    }
}

} // namespace yt2mp3::ui
