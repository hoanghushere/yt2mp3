#include "ui/SettingsOverlay.h"
#include "ui/LookAndFeel.h"

#include <algorithm>

namespace yt2mp3::ui
{

SettingsOverlay::SettingsOverlay()
{
    setVisible(false);
    setWantsKeyboardFocus(true);

    headerLabel.setText("Settings", juce::dontSendNotification);
    headerLabel.setFont(makeFontOptions(15.0f, true));
    headerLabel.setColour(juce::Label::textColourId, Theme::colour(Theme::kTextPrimary));
    addAndMakeVisible(headerLabel);

    closeButton.setTooltip("Close settings");
    closeButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    closeButton.onClick = [this] { closeOverlay(); };
    addAndMakeVisible(closeButton);

    const auto configureLabel = [this](juce::Label& lbl, const juce::String& text)
    {
        lbl.setText(text, juce::dontSendNotification);
        lbl.setFont(makeFontOptions(12.0f, true));
        lbl.setColour(juce::Label::textColourId, Theme::colour(Theme::kTextSecondary));
        lbl.setJustificationType(juce::Justification::centredLeft);
        addAndMakeVisible(lbl);
    };

    const auto configureEditor = [this](juce::TextEditor& ed, const juce::String& placeholder)
    {
        ed.setMultiLine(false);
        ed.setReturnKeyStartsNewLine(false);
        ed.setScrollbarsShown(false);
        ed.setFont(makeMonoFontOptions(11.5f));
        ed.setIndents(7, 0);
        ed.setTextToShowWhenEmpty(placeholder, Theme::colour(Theme::kTextMuted));
        addAndMakeVisible(ed);
    };

    configureLabel(cacheDirLabel, "Cache Folder");
   #if JUCE_WINDOWS
    configureEditor(cacheDirEditor, "%USERPROFILE%\\Music\\YT2MP3\\Cache");
   #else
    configureEditor(cacheDirEditor, "~/Music/YT2MP3/Cache");
   #endif
    cacheBrowseButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    cacheBrowseButton.setTooltip("Choose cache directory");
    cacheBrowseButton.onClick = [this] { browseDirectory(); };
    addAndMakeVisible(cacheBrowseButton);

    cacheRevealButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    cacheRevealButton.setTooltip("Open cache folder in Finder / Explorer");
    cacheRevealButton.onClick = [this] { revealCacheFolder(); };
    addAndMakeVisible(cacheRevealButton);

   #if JUCE_WINDOWS
    const juce::String autoDetectPlaceholder("Auto-detect (winget / scoop / PATH)");
   #else
    const juce::String autoDetectPlaceholder("Auto-detect (Homebrew / PATH)");
   #endif

    configureLabel(ytdlpLabel, "yt-dlp Path");
    configureEditor(ytdlpEditor, autoDetectPlaceholder);
    ytdlpBrowseButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    ytdlpBrowseButton.setTooltip("Select custom yt-dlp binary");
    ytdlpBrowseButton.onClick = [this] { browseExecutable(ytdlpEditor, "Select yt-dlp executable"); };
    addAndMakeVisible(ytdlpBrowseButton);

    configureLabel(ffmpegLabel, "ffmpeg Path");
    configureEditor(ffmpegEditor, autoDetectPlaceholder);
    ffmpegBrowseButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    ffmpegBrowseButton.setTooltip("Select custom ffmpeg binary");
    ffmpegBrowseButton.onClick = [this] { browseExecutable(ffmpegEditor, "Select ffmpeg executable"); };
    addAndMakeVisible(ffmpegBrowseButton);

    diagnosticLabel.setFont(makeFontOptions(11.5f));
    diagnosticLabel.setColour(juce::Label::textColourId, Theme::colour(Theme::kTextSecondary));
    diagnosticLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(diagnosticLabel);

    autoDetectButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    autoDetectButton.getProperties().set("yt2mp3_accent", "cyan");
    autoDetectButton.setTooltip("Detect fastest native yt-dlp & ffmpeg binaries on this machine");
    autoDetectButton.onClick = [this]
    {
        if (onAutoDetectRequested)
        {
            const auto detected = onAutoDetectRequested();
            if (!detected.settings.ytdlpPath.empty())
                ytdlpEditor.setText(juce::String(detected.settings.ytdlpPath), juce::dontSendNotification);
            if (!detected.settings.ffmpegPath.empty())
                ffmpegEditor.setText(juce::String(detected.settings.ffmpegPath), juce::dontSendNotification);
            diagnosticLabel.setText(detected.diagnosticMessage, juce::dontSendNotification);
        }
        else
        {
            ytdlpEditor.clear();
            ffmpegEditor.clear();
            diagnosticLabel.setText("Reset binary overrides to automatic PATH detection.", juce::dontSendNotification);
        }
    };
    addAndMakeVisible(autoDetectButton);

    cancelButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    cancelButton.onClick = [this] { closeOverlay(); };
    addAndMakeVisible(cancelButton);

    saveButton.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    saveButton.getProperties().set("yt2mp3_accent", "orange");
    saveButton.getProperties().set("yt2mp3_bold", true);
    saveButton.onClick = [this] { saveAndClose(); };
    addAndMakeVisible(saveButton);
}

SettingsOverlay::~SettingsOverlay()
{
    activeFileChooser.reset();
}

void SettingsOverlay::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xCC101010));

    if (dialogBounds.isEmpty())
        return;

    const auto card = dialogBounds.toFloat().reduced(0.5f);

    // Subtle elevation shadow
    g.setColour(juce::Colours::black.withAlpha(0.45f));
    g.fillRoundedRectangle(card.translated(0.0f, 3.0f).expanded(2.0f), 8.0f);

    g.setColour(Theme::colour(Theme::kSurface));
    g.fillRoundedRectangle(card, 7.0f);

    g.setColour(Theme::colour(Theme::kBorder));
    g.drawRoundedRectangle(card, 7.0f, 1.0f);

    // Header divider
    const float dividerY = static_cast<float>(dialogBounds.getY() + 42);
    g.setColour(Theme::colour(Theme::kBorderSubtle));
    g.drawHorizontalLine(static_cast<int>(dividerY),
                         static_cast<float>(dialogBounds.getX() + 12),
                         static_cast<float>(dialogBounds.getRight() - 12));
}

void SettingsOverlay::resized()
{
    const int cardW = std::clamp(getWidth() - 32, 320, 490);
    const int cardH = std::clamp(getHeight() - 24, 224, 248);
    dialogBounds = getLocalBounds().withSizeKeepingCentre(cardW, cardH);

    auto area = dialogBounds.reduced(14, 10);

    // Header
    auto headerRow = area.removeFromTop(26);
    closeButton.setBounds(headerRow.removeFromRight(26));
    headerLabel.setBounds(headerRow);

    area.removeFromTop(14);

    const int labelW = 86;
    const int rowH = 26;
    const int rowGap = 9;
    const int browseW = 68;
    const int openW = 54;

    // Cache Folder row
    auto cacheRow = area.removeFromTop(rowH);
    cacheDirLabel.setBounds(cacheRow.removeFromLeft(labelW));
    cacheRevealButton.setBounds(cacheRow.removeFromRight(openW));
    cacheRow.removeFromRight(6);
    cacheBrowseButton.setBounds(cacheRow.removeFromRight(browseW));
    cacheRow.removeFromRight(6);
    cacheDirEditor.setBounds(cacheRow);

    area.removeFromTop(rowGap);

    // yt-dlp row
    auto ytdlpRow = area.removeFromTop(rowH);
    ytdlpLabel.setBounds(ytdlpRow.removeFromLeft(labelW));
    ytdlpBrowseButton.setBounds(ytdlpRow.removeFromRight(browseW));
    ytdlpRow.removeFromRight(6);
    ytdlpEditor.setBounds(ytdlpRow);

    area.removeFromTop(rowGap);

    // ffmpeg row
    auto ffmpegRow = area.removeFromTop(rowH);
    ffmpegLabel.setBounds(ffmpegRow.removeFromLeft(labelW));
    ffmpegBrowseButton.setBounds(ffmpegRow.removeFromRight(browseW));
    ffmpegRow.removeFromRight(6);
    ffmpegEditor.setBounds(ffmpegRow);

    area.removeFromTop(8);
    diagnosticLabel.setBounds(area.removeFromTop(20));

    // Footer buttons
    auto footer = area.removeFromBottom(28);
    autoDetectButton.setBounds(footer.removeFromLeft(94));
    saveButton.setBounds(footer.removeFromRight(72));
    footer.removeFromRight(8);
    cancelButton.setBounds(footer.removeFromRight(72));
}

void SettingsOverlay::mouseDown(const juce::MouseEvent& event)
{
    if (!dialogBounds.contains(event.getPosition()))
        closeOverlay();
}

bool SettingsOverlay::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        closeOverlay();
        return true;
    }
    return false;
}

void SettingsOverlay::openWithSettings(const yt2mp3::AppSettings& settings)
{
    cacheDirEditor.setText(juce::String::fromUTF8(settings.cacheDirectory.data(),
                                                  static_cast<int>(settings.cacheDirectory.size())),
                           juce::dontSendNotification);
    ytdlpEditor.setText(juce::String::fromUTF8(settings.ytdlpPath.data(),
                                               static_cast<int>(settings.ytdlpPath.size())),
                        juce::dontSendNotification);
    ffmpegEditor.setText(juce::String::fromUTF8(settings.ffmpegPath.data(),
                                                static_cast<int>(settings.ffmpegPath.size())),
                         juce::dontSendNotification);
    diagnosticLabel.setText({}, juce::dontSendNotification);

    setVisible(true);
    toFront(true);
    grabKeyboardFocus();
}

void SettingsOverlay::closeOverlay()
{
    activeFileChooser.reset();
    setVisible(false);
}

void SettingsOverlay::browseDirectory()
{
    const juce::String rawPath = cacheDirEditor.getText().trim();
    const juce::File initialDir = juce::File::isAbsolutePath(rawPath)
                                      ? juce::File(rawPath)
                                      : juce::File();
    activeFileChooser = std::make_unique<juce::FileChooser>(
        "Select YT2MP3 Cache Folder",
        initialDir.isDirectory() ? initialDir : juce::File::getSpecialLocation(juce::File::userMusicDirectory),
        juce::String(),
        true,
        false,
        this);

    const int flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories;
    juce::Component::SafePointer<SettingsOverlay> safeThis(this);
    activeFileChooser->launchAsync(flags, [safeThis](const juce::FileChooser& chooser)
    {
        if (safeThis == nullptr)
            return;

        const auto chosen = chooser.getResult();
        if (chosen.exists() && chosen.isDirectory())
            safeThis->cacheDirEditor.setText(chosen.getFullPathName(), juce::dontSendNotification);

        safeThis->activeFileChooser.reset();
    });
}

void SettingsOverlay::browseExecutable(juce::TextEditor& targetEditor, const juce::String& title)
{
    const juce::String rawPath = targetEditor.getText().trim();
    const juce::File currentFile = juce::File::isAbsolutePath(rawPath)
                                       ? juce::File(rawPath)
                                       : juce::File();

   #if JUCE_WINDOWS
    const juce::File defaultExecDir = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    const juce::String fileFilter("*.exe;*.cmd;*.bat");
   #else
    const juce::File homebrewBin("/opt/homebrew/bin");
    const juce::File defaultExecDir = homebrewBin.isDirectory()
                                          ? homebrewBin
                                          : juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    const juce::String fileFilter;
   #endif

    const juce::File initialDir = currentFile.exists()
                                      ? currentFile.getParentDirectory()
                                      : defaultExecDir;

    activeFileChooser = std::make_unique<juce::FileChooser>(
        title,
        initialDir.exists() ? initialDir : juce::File::getSpecialLocation(juce::File::userHomeDirectory),
        fileFilter,
        true,
        false,
        this);

    const int flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    juce::Component::SafePointer<SettingsOverlay> safeThis(this);
    juce::Component::SafePointer<juce::TextEditor> safeEditor(&targetEditor);
    activeFileChooser->launchAsync(flags, [safeThis, safeEditor](const juce::FileChooser& chooser)
    {
        if (safeThis == nullptr)
            return;

        const auto chosen = chooser.getResult();
        if (chosen.existsAsFile() && safeEditor != nullptr)
            safeEditor->setText(chosen.getFullPathName(), juce::dontSendNotification);

        safeThis->activeFileChooser.reset();
    });
}

void SettingsOverlay::revealCacheFolder()
{
    const juce::String rawPath = cacheDirEditor.getText().trim();
    if (!juce::File::isAbsolutePath(rawPath))
    {
        diagnosticLabel.setText("Enter an absolute cache directory path first.", juce::dontSendNotification);
        return;
    }

    juce::File folder(rawPath);
    if (!folder.exists())
        folder.createDirectory();

    if (folder.exists())
        folder.revealToUser();
    else
        diagnosticLabel.setText("Cannot create or open cache directory.", juce::dontSendNotification);
}

void SettingsOverlay::saveAndClose()
{
    yt2mp3::AppSettings updated;
    updated.cacheDirectory = cacheDirEditor.getText().trim().toStdString();
    updated.ytdlpPath = ytdlpEditor.getText().trim().toStdString();
    updated.ffmpegPath = ffmpegEditor.getText().trim().toStdString();

    if (onSettingsSaved)
        onSettingsSaved(updated);

    closeOverlay();
}

} // namespace yt2mp3::ui
