#pragma once

#include "core/TrackRecord.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace yt2mp3::ui
{

namespace Theme
{
inline constexpr juce::uint32 kBackground       = 0xFF1E1E1E;
inline constexpr juce::uint32 kBackgroundDeep   = 0xFF171717;
inline constexpr juce::uint32 kSurface          = 0xFF262626;
inline constexpr juce::uint32 kSurfaceElevated  = 0xFF2E2E2E;
inline constexpr juce::uint32 kControlHover     = 0xFF393939;
inline constexpr juce::uint32 kControlPressed   = 0xFF222222;
inline constexpr juce::uint32 kBorder           = 0xFF3D3D3D;
inline constexpr juce::uint32 kBorderSubtle     = 0xFF313131;

inline constexpr juce::uint32 kTextPrimary      = 0xFFEAEAEA;
inline constexpr juce::uint32 kTextSecondary    = 0xFFA2A2A2;
inline constexpr juce::uint32 kTextMuted        = 0xFF6E6E6E;
inline constexpr juce::uint32 kTextOnAccent     = 0xFF141414;

inline constexpr juce::uint32 kAccentOrange     = 0xFFFF764D;
inline constexpr juce::uint32 kAccentOrangeHover= 0xFFFF8E6B;
inline constexpr juce::uint32 kAccentOrangeDown = 0xFFE05E38;

inline constexpr juce::uint32 kAccentCyan       = 0xFF38BDF8;
inline constexpr juce::uint32 kAccentCyanSoft   = 0xFF7DD3FC;
inline constexpr juce::uint32 kAccentCyanDim    = 0xFF164E63;

inline constexpr juce::uint32 kSuccessGreen     = 0xFF4ADE80;
inline constexpr juce::uint32 kWarningAmber     = 0xFFFBBF24;
inline constexpr juce::uint32 kErrorRed         = 0xFFF87171;
inline constexpr juce::uint32 kCancelRed        = 0xFFB83B3B;
inline constexpr juce::uint32 kCancelRedHover   = 0xFFD14949;
inline constexpr juce::uint32 kCancelRedDown    = 0xFF962D2D;

inline juce::Colour colour(juce::uint32 argb) noexcept
{
    return juce::Colour(argb);
}
} // namespace Theme

inline juce::FontOptions makeFontOptions(float height, bool bold = false)
{
    return juce::FontOptions(height, bold ? juce::Font::bold : juce::Font::plain);
}

inline juce::FontOptions makeMonoFontOptions(float height, bool bold = false)
{
    return juce::FontOptions(juce::Font::getDefaultMonospacedFontName(),
                             height,
                             bold ? juce::Font::bold : juce::Font::plain);
}

inline juce::String formatDurationMmSs(double durationSeconds)
{
    if (!std::isfinite(durationSeconds) || durationSeconds <= 0.0)
        return "--:--";

    const auto clampedSecs = std::clamp(std::llround(durationSeconds), 0LL, 35999999LL);
    const int totalSecs = static_cast<int>(clampedSecs);
    const int hours = totalSecs / 3600;
    const int mins = (totalSecs % 3600) / 60;
    const int secs = totalSecs % 60;

    if (hours > 0)
    {
        return juce::String::formatted("%d:%02d:%02d", hours, mins, secs);
    }
    return juce::String::formatted("%02d:%02d", mins, secs);
}

inline juce::String formatBpmDetailed(double bpm)
{
    if (!std::isfinite(bpm) || bpm <= 0.0)
        return "--";
    return juce::String(bpm, 1);
}

inline juce::String formatBpmCompact(double bpm)
{
    if (!std::isfinite(bpm) || bpm <= 0.0)
        return "--";
    const double rounded = std::round(bpm);
    if (std::abs(bpm - rounded) < 0.05)
        return juce::String(static_cast<int>(rounded));
    return juce::String(bpm, 1);
}

inline bool isFinalizedAudioFile(const std::string& mp3Path)
{
    if (mp3Path.empty())
        return false;

    const juce::String pathStr = juce::String::fromUTF8(mp3Path.data(), static_cast<int>(mp3Path.size()));
    if (!juce::File::isAbsolutePath(pathStr))
        return false;

    if (pathStr.endsWithIgnoreCase(".tmp.mp3"))
        return false;

    return juce::File(pathStr).existsAsFile();
}

/**
 * Ableton Live 12-inspired flat dark theme LookAndFeel.
 */
class AbletonLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    AbletonLookAndFeel();
    ~AbletonLookAndFeel() override = default;

    juce::Font getTextButtonFont(juce::TextButton& button, int buttonHeight) override;

    void drawButtonBackground(juce::Graphics& g,
                              juce::Button& button,
                              const juce::Colour& backgroundColour,
                              bool shouldDrawButtonAsHighlighted,
                              bool shouldDrawButtonAsDown) override;

    void drawButtonText(juce::Graphics& g,
                        juce::TextButton& button,
                        bool shouldDrawButtonAsHighlighted,
                        bool shouldDrawButtonAsDown) override;

    void fillTextEditorBackground(juce::Graphics& g,
                                  int width,
                                  int height,
                                  juce::TextEditor& textEditor) override;

    void drawTextEditorOutline(juce::Graphics& g,
                               int width,
                               int height,
                               juce::TextEditor& textEditor) override;

    int getSliderThumbRadius(juce::Slider& slider) override;

    void drawLinearSlider(juce::Graphics& g,
                          int x,
                          int y,
                          int width,
                          int height,
                          float sliderPos,
                          float minSliderPos,
                          float maxSliderPos,
                          juce::Slider::SliderStyle style,
                          juce::Slider& slider) override;

    void drawScrollbar(juce::Graphics& g,
                       juce::ScrollBar& scrollbar,
                       int x,
                       int y,
                       int width,
                       int height,
                       bool isScrollbarVertical,
                       int thumbStartPosition,
                       int thumbSize,
                       bool isMouseOver,
                       bool isMouseDown) override;

    void drawTooltip(juce::Graphics& g, const juce::String& text, int width, int height) override;

    static void drawDragGripIcon(juce::Graphics& g,
                                 juce::Rectangle<float> area,
                                 juce::Colour colour) noexcept;

    static void drawGearIcon(juce::Graphics& g,
                             juce::Rectangle<float> area,
                             juce::Colour colour) noexcept;
};

} // namespace yt2mp3::ui
