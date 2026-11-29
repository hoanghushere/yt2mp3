#include "ui/LookAndFeel.h"

#include <algorithm>
#include <cmath>

namespace yt2mp3::ui
{

AbletonLookAndFeel::AbletonLookAndFeel()
{
    setColourScheme(ColourScheme(
        Theme::kBackground,       // windowBackground
        Theme::kSurface,          // widgetBackground
        Theme::kSurfaceElevated,  // menuBackground
        Theme::kBorder,           // outline
        Theme::kTextPrimary,      // defaultText
        Theme::kSurfaceElevated,  // defaultFill
        Theme::kTextOnAccent,     // highlightedText
        Theme::kAccentOrange,     // highlightedFill
        Theme::kTextPrimary));    // menuText

    setColour(juce::ResizableWindow::backgroundColourId, Theme::colour(Theme::kBackground));

    setColour(juce::TextButton::buttonColourId, Theme::colour(Theme::kSurfaceElevated));
    setColour(juce::TextButton::buttonOnColourId, Theme::colour(Theme::kAccentOrange));
    setColour(juce::TextButton::textColourOffId, Theme::colour(Theme::kTextPrimary));
    setColour(juce::TextButton::textColourOnId, Theme::colour(Theme::kTextOnAccent));

    setColour(juce::TextEditor::backgroundColourId, Theme::colour(Theme::kBackgroundDeep));
    setColour(juce::TextEditor::textColourId, Theme::colour(Theme::kTextPrimary));
    setColour(juce::TextEditor::outlineColourId, Theme::colour(Theme::kBorder));
    setColour(juce::TextEditor::focusedOutlineColourId, Theme::colour(Theme::kAccentOrange));
    setColour(juce::TextEditor::highlightColourId, Theme::colour(Theme::kAccentCyan).withAlpha(0.28f));
    setColour(juce::TextEditor::highlightedTextColourId, Theme::colour(Theme::kTextPrimary));
    setColour(juce::CaretComponent::caretColourId, Theme::colour(Theme::kAccentOrange));

    setColour(juce::Label::textColourId, Theme::colour(Theme::kTextPrimary));

    setColour(juce::Slider::backgroundColourId, Theme::colour(Theme::kBorder));
    setColour(juce::Slider::trackColourId, Theme::colour(Theme::kAccentOrange));
    setColour(juce::Slider::thumbColourId, Theme::colour(Theme::kTextPrimary));

    setColour(juce::ScrollBar::thumbColourId, Theme::colour(Theme::kBorder));
    setColour(juce::ScrollBar::trackColourId, juce::Colours::transparentBlack);

    setColour(juce::TooltipWindow::backgroundColourId, Theme::colour(Theme::kSurfaceElevated));
    setColour(juce::TooltipWindow::textColourId, Theme::colour(Theme::kTextPrimary));
    setColour(juce::TooltipWindow::outlineColourId, Theme::colour(Theme::kBorder));
}

juce::Font AbletonLookAndFeel::getTextButtonFont(juce::TextButton& button, int buttonHeight)
{
    const float fontSize = juce::jlimit(11.0f, 13.5f, static_cast<float>(buttonHeight) * 0.52f);
    const bool bold = button.getProperties().contains("yt2mp3_bold");
    return juce::Font(makeFontOptions(fontSize, bold));
}

void AbletonLookAndFeel::drawButtonBackground(juce::Graphics& g,
                                              juce::Button& button,
                                              const juce::Colour& backgroundColour,
                                              bool shouldDrawButtonAsHighlighted,
                                              bool shouldDrawButtonAsDown)
{
    const auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
    const float corner = 4.0f;

    const juce::String accent = button.getProperties().getWithDefault("yt2mp3_accent", juce::String()).toString();

    juce::Colour fill = backgroundColour;
    juce::Colour border = Theme::colour(Theme::kBorder);

    if (accent == "orange")
    {
        fill = Theme::colour(Theme::kAccentOrange);
        if (shouldDrawButtonAsDown)
            fill = Theme::colour(Theme::kAccentOrangeDown);
        else if (shouldDrawButtonAsHighlighted)
            fill = Theme::colour(Theme::kAccentOrangeHover);
        border = fill.brighter(0.15f);
    }
    else if (accent == "danger")
    {
        fill = Theme::colour(Theme::kCancelRed);
        if (shouldDrawButtonAsDown)
            fill = Theme::colour(Theme::kCancelRedDown);
        else if (shouldDrawButtonAsHighlighted)
            fill = Theme::colour(Theme::kCancelRedHover);
        border = fill.brighter(0.15f);
    }
    else if (accent == "cyan")
    {
        fill = Theme::colour(Theme::kAccentCyanDim);
        if (shouldDrawButtonAsDown)
            fill = fill.darker(0.2f);
        else if (shouldDrawButtonAsHighlighted)
            fill = fill.brighter(0.16f);
        border = Theme::colour(Theme::kAccentCyan).withAlpha(0.6f);
    }
    else
    {
        if (button.getToggleState())
            fill = Theme::colour(Theme::kAccentOrange);
        else if (shouldDrawButtonAsDown)
            fill = Theme::colour(Theme::kControlPressed);
        else if (shouldDrawButtonAsHighlighted)
            fill = Theme::colour(Theme::kControlHover);
    }

    if (!button.isEnabled())
    {
        fill = fill.withAlpha(0.45f);
        border = border.withAlpha(0.45f);
    }

    g.setColour(fill);
    g.fillRoundedRectangle(bounds, corner);

    g.setColour(border);
    g.drawRoundedRectangle(bounds, corner, 1.0f);
}

void AbletonLookAndFeel::drawButtonText(juce::Graphics& g,
                                        juce::TextButton& button,
                                        bool shouldDrawButtonAsHighlighted,
                                        bool shouldDrawButtonAsDown)
{
    juce::ignoreUnused(shouldDrawButtonAsHighlighted, shouldDrawButtonAsDown);

    const auto font = getTextButtonFont(button, button.getHeight());
    g.setFont(font);

    const juce::String accent = button.getProperties().getWithDefault("yt2mp3_accent", juce::String()).toString();
    juce::Colour textColour;

    if (accent == "orange" || button.getToggleState())
    {
        textColour = Theme::colour(Theme::kTextOnAccent);
    }
    else if (accent == "danger")
    {
        textColour = juce::Colours::white;
    }
    else if (accent == "cyan")
    {
        textColour = Theme::colour(Theme::kAccentCyanSoft);
    }
    else
    {
        textColour = button.findColour(button.getToggleState()
                                           ? juce::TextButton::textColourOnId
                                           : juce::TextButton::textColourOffId);
    }

    if (!button.isEnabled())
        textColour = textColour.withAlpha(0.42f);

    g.setColour(textColour);

    const int leftIndent = std::min(8, button.getWidth() / 6);
    const auto textArea = button.getLocalBounds().reduced(leftIndent, 2);
    g.drawFittedText(button.getButtonText(),
                     textArea,
                     juce::Justification::centred,
                     1,
                     0.85f);
}

void AbletonLookAndFeel::fillTextEditorBackground(juce::Graphics& g,
                                                  int width,
                                                  int height,
                                                  juce::TextEditor& textEditor)
{
    const auto bounds = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)).reduced(0.5f);
    g.setColour(textEditor.findColour(juce::TextEditor::backgroundColourId));
    g.fillRoundedRectangle(bounds, 4.0f);
}

void AbletonLookAndFeel::drawTextEditorOutline(juce::Graphics& g,
                                               int width,
                                               int height,
                                               juce::TextEditor& textEditor)
{
    if (!textEditor.isEnabled())
        return;

    const auto bounds = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)).reduced(0.5f);
    const bool focused = textEditor.hasKeyboardFocus(true) && !textEditor.isReadOnly();
    g.setColour(textEditor.findColour(focused
                                          ? juce::TextEditor::focusedOutlineColourId
                                          : juce::TextEditor::outlineColourId));
    g.drawRoundedRectangle(bounds, 4.0f, focused ? 1.25f : 1.0f);
}

int AbletonLookAndFeel::getSliderThumbRadius(juce::Slider& slider)
{
    juce::ignoreUnused(slider);
    return 5;
}

void AbletonLookAndFeel::drawLinearSlider(juce::Graphics& g,
                                          int x,
                                          int y,
                                          int width,
                                          int height,
                                          float sliderPos,
                                          float minSliderPos,
                                          float maxSliderPos,
                                          juce::Slider::SliderStyle style,
                                          juce::Slider& slider)
{
    if (style != juce::Slider::LinearHorizontal && style != juce::Slider::LinearBar)
    {
        LookAndFeel_V4::drawLinearSlider(g, x, y, width, height, sliderPos, minSliderPos, maxSliderPos, style, slider);
        return;
    }

    juce::ignoreUnused(minSliderPos, maxSliderPos);

    const float trackHeight = 3.0f;
    const float centerY = static_cast<float>(y) + static_cast<float>(height) * 0.5f;
    const float startX = static_cast<float>(x);
    const float endX = static_cast<float>(x + width);
    const float clampedPos = juce::jlimit(startX, endX, sliderPos);

    // Base track
    g.setColour(slider.findColour(juce::Slider::backgroundColourId));
    g.fillRoundedRectangle(startX, centerY - trackHeight * 0.5f, static_cast<float>(width), trackHeight, trackHeight * 0.5f);

    // Active track fill
    const float activeWidth = std::max(0.0f, clampedPos - startX);
    if (activeWidth > 0.5f)
    {
        g.setColour(slider.findColour(juce::Slider::trackColourId));
        g.fillRoundedRectangle(startX, centerY - trackHeight * 0.5f, activeWidth, trackHeight, trackHeight * 0.5f);
    }

    // Thumb
    const float radius = slider.isMouseOverOrDragging() ? 5.5f : 4.5f;
    const juce::Rectangle<float> thumbBounds(clampedPos - radius, centerY - radius, radius * 2.0f, radius * 2.0f);
    g.setColour(Theme::colour(Theme::kBackgroundDeep));
    g.fillEllipse(thumbBounds.expanded(1.2f));

    g.setColour(slider.findColour(juce::Slider::thumbColourId));
    g.fillEllipse(thumbBounds);
}

void AbletonLookAndFeel::drawScrollbar(juce::Graphics& g,
                                       juce::ScrollBar& scrollbar,
                                       int x,
                                       int y,
                                       int width,
                                       int height,
                                       bool isScrollbarVertical,
                                       int thumbStartPosition,
                                       int thumbSize,
                                       bool isMouseOver,
                                       bool isMouseDown)
{
    juce::ignoreUnused(scrollbar);

    if (thumbSize <= 0)
        return;

    juce::Rectangle<float> thumb;
    if (isScrollbarVertical)
        thumb = juce::Rectangle<float>(static_cast<float>(x + 1),
                                       static_cast<float>(thumbStartPosition),
                                       static_cast<float>(std::max(2, width - 2)),
                                       static_cast<float>(thumbSize));
    else
        thumb = juce::Rectangle<float>(static_cast<float>(thumbStartPosition),
                                       static_cast<float>(y + 1),
                                       static_cast<float>(thumbSize),
                                       static_cast<float>(std::max(2, height - 2)));

    auto colour = Theme::colour(Theme::kBorder);
    if (isMouseDown)
        colour = Theme::colour(Theme::kAccentOrange);
    else if (isMouseOver)
        colour = Theme::colour(Theme::kTextMuted);

    g.setColour(colour);
    g.fillRoundedRectangle(thumb, 2.0f);
}

void AbletonLookAndFeel::drawTooltip(juce::Graphics& g, const juce::String& text, int width, int height)
{
    const auto bounds = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)).reduced(0.5f);
    g.setColour(Theme::colour(Theme::kSurfaceElevated));
    g.fillRoundedRectangle(bounds, 4.0f);
    g.setColour(Theme::colour(Theme::kBorder));
    g.drawRoundedRectangle(bounds, 4.0f, 1.0f);

    g.setColour(Theme::colour(Theme::kTextPrimary));
    g.setFont(makeFontOptions(12.0f));
    g.drawFittedText(text, juce::Rectangle<int>(width, height).reduced(6, 2), juce::Justification::centred, 2);
}

void AbletonLookAndFeel::drawDragGripIcon(juce::Graphics& g,
                                          juce::Rectangle<float> area,
                                          juce::Colour colour) noexcept
{
    g.setColour(colour);
    const float lineW = std::min(10.0f, area.getWidth());
    const float lineH = 1.4f;
    const float cx = area.getCentreX();
    const float cy = area.getCentreY();
    const float left = cx - lineW * 0.5f;

    g.fillRoundedRectangle(left, cy - 3.6f, lineW, lineH, 0.7f);
    g.fillRoundedRectangle(left, cy - 0.7f, lineW, lineH, 0.7f);
    g.fillRoundedRectangle(left, cy + 2.2f, lineW, lineH, 0.7f);
}

void AbletonLookAndFeel::drawGearIcon(juce::Graphics& g,
                                      juce::Rectangle<float> area,
                                      juce::Colour colour) noexcept
{
    const float size = std::min(area.getWidth(), area.getHeight());
    const float cx = area.getCentreX();
    const float cy = area.getCentreY();
    const float outerR = size * 0.44f;
    const float innerR = size * 0.30f;
    const float holeR = size * 0.14f;

    juce::Path gear;
    constexpr int kTeeth = 8;
    const float step = juce::MathConstants<float>::twoPi / static_cast<float>(kTeeth);

    for (int i = 0; i < kTeeth; ++i)
    {
        const float a0 = static_cast<float>(i) * step;
        const float a1 = a0 + step * 0.22f;
        const float a2 = a0 + step * 0.48f;
        const float a3 = a0 + step * 0.72f;

        const auto p0 = juce::Point<float>(cx + innerR * std::cos(a0), cy + innerR * std::sin(a0));
        const auto p1 = juce::Point<float>(cx + outerR * std::cos(a1), cy + outerR * std::sin(a1));
        const auto p2 = juce::Point<float>(cx + outerR * std::cos(a2), cy + outerR * std::sin(a2));
        const auto p3 = juce::Point<float>(cx + innerR * std::cos(a3), cy + innerR * std::sin(a3));

        if (i == 0)
            gear.startNewSubPath(p0);
        else
            gear.lineTo(p0);

        gear.lineTo(p1);
        gear.lineTo(p2);
        gear.lineTo(p3);
    }
    gear.closeSubPath();

    g.setColour(colour);
    g.strokePath(gear, juce::PathStrokeType(1.35f));
    g.drawEllipse(cx - holeR, cy - holeR, holeR * 2.0f, holeR * 2.0f, 1.35f);
}

} // namespace yt2mp3::ui
