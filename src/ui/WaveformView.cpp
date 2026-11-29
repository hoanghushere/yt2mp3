#include "ui/WaveformView.h"
#include "ui/LookAndFeel.h"

#include <algorithm>
#include <cmath>

namespace yt2mp3::ui
{

//==============================================================================
// WaveformView::CornerDragGrip
//==============================================================================
WaveformView::CornerDragGrip::CornerDragGrip()
{
    setMouseCursor(juce::MouseCursor::DraggingHandCursor);
    setTooltip("Drag MP3 directly into Ableton Live");
    setVisible(false);
}

void WaveformView::CornerDragGrip::setAudioFilePath(const juce::String& filePath)
{
    mp3FilePath = filePath;
    const bool ready = isFinalizedAudioFile(mp3FilePath.toStdString());
    setVisible(ready);
    repaint();
}

void WaveformView::CornerDragGrip::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
    const auto bg = hovered ? Theme::colour(Theme::kAccentOrange)
                            : Theme::colour(Theme::kSurfaceElevated).withAlpha(0.92f);
    const auto border = hovered ? Theme::colour(Theme::kAccentOrangeHover)
                                : Theme::colour(Theme::kAccentOrange).withAlpha(0.7f);
    const auto fg = hovered ? Theme::colour(Theme::kTextOnAccent)
                            : Theme::colour(Theme::kTextPrimary);

    g.setColour(bg);
    g.fillRoundedRectangle(bounds, 4.0f);
    g.setColour(border);
    g.drawRoundedRectangle(bounds, 4.0f, 1.0f);

    const auto inner = getLocalBounds().reduced(6, 2);
    AbletonLookAndFeel::drawDragGripIcon(g, inner.withWidth(10).toFloat(), hovered ? fg : Theme::colour(Theme::kAccentOrange));

    g.setColour(fg);
    g.setFont(makeFontOptions(10.5f, true));
    g.drawText("DRAG", inner.withTrimmedLeft(12), juce::Justification::centred, false);
}

void WaveformView::CornerDragGrip::mouseEnter(const juce::MouseEvent& event)
{
    juce::ignoreUnused(event);
    hovered = true;
    repaint();
}

void WaveformView::CornerDragGrip::mouseExit(const juce::MouseEvent& event)
{
    juce::ignoreUnused(event);
    hovered = false;
    repaint();
}

void WaveformView::CornerDragGrip::mouseDown(const juce::MouseEvent& event)
{
    juce::ignoreUnused(event);
    dragTriggered = false;
}

void WaveformView::CornerDragGrip::mouseDrag(const juce::MouseEvent& event)
{
    if (dragTriggered || event.getDistanceFromDragStart() < 4)
        return;

    if (!isFinalizedAudioFile(mp3FilePath.toStdString()))
    {
        setVisible(false);
        return;
    }

    dragTriggered = true;
    juce::Component::SafePointer<CornerDragGrip> safeThis(this);
    const bool started = juce::DragAndDropContainer::performExternalDragDropOfFiles(
        { mp3FilePath },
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

void WaveformView::CornerDragGrip::mouseUp(const juce::MouseEvent& event)
{
    juce::ignoreUnused(event);
    dragTriggered = false;
}

//==============================================================================
// WaveformView
//==============================================================================
WaveformView::WaveformView()
{
    setOpaque(true);
    addChildComponent(cornerDragGrip);
}

WaveformView::~WaveformView()
{
    stopTimer();
}

void WaveformView::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds();
    if (bounds.isEmpty())
        return;

    const float scaleFactor = std::max(1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (!waveformCacheValid
        || cachedLogicalWidth != bounds.getWidth()
        || cachedLogicalHeight != bounds.getHeight()
        || std::abs(cachedScaleFactor - scaleFactor) > 0.01f)
    {
        rebuildWaveformCache(scaleFactor);
    }

    // Blit offscreen cached waveform image (CoreGraphics clips automatically to dirtyRect).
    if (cachedWaveformImage.isValid())
        g.drawImage(cachedWaveformImage, bounds.toFloat());
    else
        g.fillAll(Theme::colour(Theme::kBackgroundDeep));

    if (!peaks.empty())
    {
        const float px = normalizedToPixelX(playheadNorm);

        // Subtle played-region tint intersected with the current clip rect.
        if (px > 1.0f)
        {
            const auto playedArea = bounds.toFloat().withWidth(px);
            const auto clip = g.getClipBounds().toFloat().getIntersection(playedArea);
            if (!clip.isEmpty())
            {
                g.setColour(Theme::colour(Theme::kAccentCyan).withAlpha(0.06f));
                g.fillRect(clip);
            }
        }

        // Crisp playhead line + top cue cap
        const auto playheadArea = juce::Rectangle<float>(px - 5.0f, 0.0f, 10.0f, static_cast<float>(bounds.getHeight()));
        if (g.getClipBounds().toFloat().intersects(playheadArea))
        {
            g.setColour(Theme::colour(Theme::kAccentOrange).withAlpha(0.28f));
            g.fillRect(px - 2.5f, 1.0f, 5.0f, static_cast<float>(bounds.getHeight() - 2));

            g.setColour(Theme::colour(Theme::kAccentOrange));
            g.fillRect(px - 0.85f, 1.0f, 1.7f, static_cast<float>(bounds.getHeight() - 2));

            juce::Path cap;
            cap.addTriangle(px - 4.5f, 1.0f, px + 4.5f, 1.0f, px, 7.0f);
            g.fillPath(cap);
        }

        lastPlayheadPixelX = px;
    }

    // Crisp outer border
    g.setColour(Theme::colour(Theme::kBorderSubtle));
    g.drawRoundedRectangle(bounds.toFloat().reduced(0.5f), 5.0f, 1.0f);
}

void WaveformView::resized()
{
    invalidateCache();

    const int gripW = 62;
    const int gripH = 20;
    cornerDragGrip.setBounds(getWidth() - gripW - 8, 7, gripW, gripH);
}

void WaveformView::mouseDown(const juce::MouseEvent& event)
{
    if (peaks.empty() || !event.mods.isLeftButtonDown())
        return;

    isSeekingDrag = true;
    handleSeekAtPixelX(event.x);
}

void WaveformView::mouseDrag(const juce::MouseEvent& event)
{
    if (!isSeekingDrag || peaks.empty())
        return;

    handleSeekAtPixelX(event.x);
}

void WaveformView::mouseUp(const juce::MouseEvent& event)
{
    juce::ignoreUnused(event);
    isSeekingDrag = false;
}

void WaveformView::setPeaks(std::vector<yt2mp3::PeakPair> newPeaks,
                            const juce::String& finalizedMp3Path)
{
    peaks = std::move(newPeaks);
    setMouseCursor(peaks.empty() ? juce::MouseCursor::NormalCursor
                                 : juce::MouseCursor::PointingHandCursor);
    cornerDragGrip.setAudioFilePath(finalizedMp3Path);
    invalidateCache();
    repaint();
}

void WaveformView::setPlaceholderMessage(const juce::String& message)
{
    if (placeholderText == message)
        return;

    placeholderText = message;
    if (peaks.empty())
    {
        invalidateCache();
        repaint();
    }
}

void WaveformView::clear()
{
    stopTimer();
    playingState = false;
    peaks.clear();
    playheadNorm = 0.0;
    lastPlayheadPixelX = 0.0f;
    cornerDragGrip.setAudioFilePath({});
    setMouseCursor(juce::MouseCursor::NormalCursor);
    invalidateCache();
    repaint();
}

void WaveformView::setPlaying(bool isPlaying)
{
    if (playingState == isPlaying)
    {
        if (playingState && !isTimerRunning())
            startTimerHz(60);
        else if (!playingState && isTimerRunning())
            stopTimer();
        return;
    }

    playingState = isPlaying;
    if (playingState)
    {
        if (!isTimerRunning())
            startTimerHz(60);
    }
    else
    {
        stopTimer();
        if (playheadNormalizedProvider)
            setPlayheadNormalized(playheadNormalizedProvider());
    }
}

void WaveformView::setPlayheadNormalized(double normalizedPosition)
{
    const double clamped = std::clamp(normalizedPosition, 0.0, 1.0);
    const float newX = normalizedToPixelX(clamped);
    const float oldX = lastPlayheadPixelX;
    playheadNorm = clamped;

    if (getWidth() <= 0 || getHeight() <= 0)
        return;

    if (std::abs(newX - oldX) < 0.35f)
        return;

    const int minX = static_cast<int>(std::floor(std::min(oldX, newX))) - 8;
    const int maxX = static_cast<int>(std::ceil(std::max(oldX, newX))) + 8;
    const auto dirtyRect = juce::Rectangle<int>(minX, 0, maxX - minX + 1, getHeight())
                               .getIntersection(getLocalBounds());

    if (!dirtyRect.isEmpty())
        repaint(dirtyRect);
}

void WaveformView::timerCallback()
{
    if (isPlayingProvider && !isPlayingProvider())
    {
        setPlaying(false);
        if (onPlaybackStoppedExternally)
            onPlaybackStoppedExternally();
        return;
    }

    if (playheadNormalizedProvider)
        setPlayheadNormalized(playheadNormalizedProvider());
}

void WaveformView::invalidateCache() noexcept
{
    waveformCacheValid = false;
}

void WaveformView::rebuildWaveformCache(float scaleFactor)
{
    const int logicalW = getWidth();
    const int logicalH = getHeight();
    if (logicalW <= 0 || logicalH <= 0)
        return;

    const int physW = std::max(1, static_cast<int>(std::ceil(static_cast<float>(logicalW) * scaleFactor)));
    const int physH = std::max(1, static_cast<int>(std::ceil(static_cast<float>(logicalH) * scaleFactor)));

    if (!cachedWaveformImage.isValid()
        || cachedWaveformImage.getWidth() != physW
        || cachedWaveformImage.getHeight() != physH)
    {
        cachedWaveformImage = juce::Image(juce::Image::ARGB, physW, physH, true);
    }
    else
    {
        cachedWaveformImage.clear(cachedWaveformImage.getBounds());
    }

    juce::Graphics g(cachedWaveformImage);
    g.addTransform(juce::AffineTransform::scale(scaleFactor));

    const auto area = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(logicalW), static_cast<float>(logicalH));
    g.setColour(Theme::colour(Theme::kBackgroundDeep));
    g.fillRoundedRectangle(area, 5.0f);

    // Subtle quarter grid lines
    g.setColour(Theme::colour(Theme::kSurface).withAlpha(0.7f));
    for (int q = 1; q <= 3; ++q)
    {
        const float gx = area.getWidth() * (static_cast<float>(q) * 0.25f);
        g.drawVerticalLine(static_cast<int>(std::round(gx)), 4.0f, area.getHeight() - 4.0f);
    }

    const float midY = area.getCentreY();
    g.setColour(Theme::colour(Theme::kBorderSubtle));
    g.drawHorizontalLine(static_cast<int>(std::round(midY)), 4.0f, area.getWidth() - 4.0f);

    if (peaks.empty())
    {
        g.setColour(Theme::colour(Theme::kTextMuted));
        g.setFont(makeFontOptions(12.5f));
        g.drawFittedText(placeholderText,
                         juce::Rectangle<int>(logicalW, logicalH).reduced(16, 8),
                         juce::Justification::centred,
                         2);
    }
    else
    {
        const int padX = 4;
        const int drawW = std::max(1, logicalW - padX * 2);
        const float halfH = std::max(4.0f, (area.getHeight() * 0.5f) - 8.0f);
        const std::size_t numBins = peaks.size();

        const auto outerCyan = Theme::colour(Theme::kAccentCyan).withAlpha(0.84f);
        const auto innerCyan = Theme::colour(Theme::kAccentCyanSoft).withAlpha(0.42f);

        for (int px = 0; px < drawW; ++px)
        {
            const std::size_t binStart = (static_cast<std::size_t>(px) * numBins) / static_cast<std::size_t>(drawW);
            const std::size_t binEnd = std::max(
                binStart + 1,
                ((static_cast<std::size_t>(px) + 1) * numBins) / static_cast<std::size_t>(drawW));

            float minSample = 1.0f;
            float maxSample = -1.0f;
            for (std::size_t b = binStart; b < std::min(binEnd, numBins); ++b)
            {
                minSample = std::min(minSample, peaks[b].minVal);
                maxSample = std::max(maxSample, peaks[b].maxVal);
            }

            minSample = std::clamp(minSample, -1.0f, 1.0f);
            maxSample = std::clamp(maxSample, -1.0f, 1.0f);
            if (minSample > maxSample)
                std::swap(minSample, maxSample);

            float topY = midY - maxSample * halfH;
            float botY = midY - minSample * halfH;
            if (botY - topY < 1.0f)
            {
                topY = midY - 0.5f;
                botY = midY + 0.5f;
            }

            const float drawX = static_cast<float>(padX + px);
            g.setColour(outerCyan);
            g.fillRect(drawX, topY, 1.0f, botY - topY);

            const float barH = botY - topY;
            if (barH > 4.0f)
            {
                const float inset = barH * 0.22f;
                g.setColour(innerCyan);
                g.fillRect(drawX, topY + inset, 1.0f, std::max(1.0f, barH - inset * 2.0f));
            }
        }
    }

    cachedLogicalWidth = logicalW;
    cachedLogicalHeight = logicalH;
    cachedScaleFactor = scaleFactor;
    waveformCacheValid = true;
}

float WaveformView::normalizedToPixelX(double norm) const noexcept
{
    const float w = static_cast<float>(std::max(1, getWidth() - 8));
    return 4.0f + static_cast<float>(std::clamp(norm, 0.0, 1.0)) * w;
}

void WaveformView::handleSeekAtPixelX(int pixelX)
{
    const int drawW = std::max(1, getWidth() - 8);
    const double norm = std::clamp(static_cast<double>(pixelX - 4) / static_cast<double>(drawW), 0.0, 1.0);
    setPlayheadNormalized(norm);
    if (onSeekRequested)
        onSeekRequested(norm);
}

} // namespace yt2mp3::ui
