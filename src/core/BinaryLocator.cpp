#include "core/BinaryLocator.h"
#include "core/PathUtils.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#if defined(_WIN32)
    #include <io.h>
#else
    #include <unistd.h>
#endif

namespace yt2mp3
{

namespace
{

namespace fs = std::filesystem;

std::string expandLeadingTilde(const std::string& rawPath)
{
    if (rawPath.empty() || rawPath[0] != '~')
        return rawPath;

    if (rawPath.size() == 1 || rawPath[1] == '/' || rawPath[1] == '\\')
    {
#if defined(_WIN32)
        std::string home;
        if (const wchar_t* homeW = _wgetenv(L"HOME"); homeW != nullptr && *homeW != L'\0')
            home = utf8FromWide(homeW);
        else if (const wchar_t* profileW = _wgetenv(L"USERPROFILE"); profileW != nullptr && *profileW != L'\0')
            home = utf8FromWide(profileW);

        if (!home.empty())
            return home + rawPath.substr(1);
#else
        const char* home = std::getenv("HOME");
        if (home != nullptr && *home != '\0')
            return std::string(home) + rawPath.substr(1);
#endif
    }

    return rawPath;
}

bool isExecutableFile(const fs::path& candidate)
{
    if (candidate.empty())
        return false;

    std::error_code ec;
    const auto status = fs::status(candidate, ec);
    if (ec || !fs::is_regular_file(status))
        return false;

#if defined(_WIN32)
    return _waccess(candidate.c_str(), 0) == 0;
#else
    return ::access(candidate.c_str(), X_OK) == 0;
#endif
}

bool containsBytes(const char* haystack, std::size_t haystackSize, const char* needle, std::size_t needleSize) noexcept
{
    if (needleSize == 0 || haystackSize < needleSize)
        return false;

    const char* found = std::search(haystack, haystack + haystackSize, needle, needle + needleSize);
    return found != (haystack + haystackSize);
}

/**
 * Distinguishes fast native/Homebrew/Python-shebang yt-dlp installations from self-extracting
 * PyInstaller one-file binaries (which add ~0.8-1.5s extraction latency on every launch).
 */
bool isFastNonPyInstallerBinary(const fs::path& binaryPath)
{
    std::ifstream file(binaryPath, std::ios::binary | std::ios::ate);
    if (!file.is_open())
        return false;

    const auto fileSize = file.tellg();
    if (fileSize < 2)
        return false;

    file.seekg(0, std::ios::beg);
    std::array<char, 2> header {};
    if (file.read(header.data(), static_cast<std::streamsize>(header.size())))
    {
        // Shebang scripts (e.g. Homebrew #!/opt/homebrew/opt/python.../python3) start immediately.
        if (header[0] == '#' && header[1] == '!')
            return true;
    }

    // PyInstaller one-file executables embed a MEI cookie near the trailer or runtime marker.
    constexpr std::streamoff kTailScanBytes = 131072;
    const auto totalBytes = static_cast<std::streamoff>(fileSize);
    const auto offset = std::max<std::streamoff>(0, totalBytes - kTailScanBytes);
    const auto bytesToRead = static_cast<std::size_t>(totalBytes - offset);

    std::vector<char> tail(bytesToRead);
    file.seekg(offset, std::ios::beg);
    if (!file.read(tail.data(), static_cast<std::streamsize>(bytesToRead)))
        return true;

    static constexpr char kPyInstallerCookie[] = { 'M', 'E', 'I', '\x0c', '\x0b', '\x0a', '\x0b', '\x0e' };
    static constexpr char kPyInstallerRuntime[] = "pyi-runtime-tmpdir";

    if (containsBytes(tail.data(), tail.size(), kPyInstallerCookie, sizeof(kPyInstallerCookie))
        || containsBytes(tail.data(), tail.size(), kPyInstallerRuntime, sizeof(kPyInstallerRuntime) - 1))
    {
        return false;
    }

    return true;
}

void appendUniqueDirectory(std::vector<fs::path>& dirs, const fs::path& dir)
{
    if (dir.empty())
        return;

    const auto normalized = dir.lexically_normal();
    for (const auto& existing : dirs)
    {
        if (existing == normalized)
            return;
    }
    dirs.push_back(normalized);
}

std::vector<fs::path> buildSearchDirectories()
{
    std::vector<fs::path> dirs;

#if defined(_WIN32)
    if (const wchar_t* localAppData = _wgetenv(L"LOCALAPPDATA"))
    {
        appendUniqueDirectory(dirs, fs::path(localAppData) / L"Microsoft" / L"WinGet" / L"Links");
        appendUniqueDirectory(dirs, fs::path(localAppData) / L"yt-dlp");
    }
    if (const wchar_t* userProfile = _wgetenv(L"USERPROFILE"))
        appendUniqueDirectory(dirs, fs::path(userProfile) / L"scoop" / L"shims");
    appendUniqueDirectory(dirs, fs::path(L"C:\\ProgramData\\chocolatey\\bin"));
    appendUniqueDirectory(dirs, fs::path(L"C:\\ffmpeg\\bin"));
    appendUniqueDirectory(dirs, fs::path(L"C:\\Program Files\\ffmpeg\\bin"));
    appendUniqueDirectory(dirs, fs::path(L"C:\\Program Files\\yt-dlp"));

    if (const wchar_t* pathEnvW = _wgetenv(L"PATH"))
    {
        std::wstringstream wss(pathEnvW);
        std::wstring segment;
        while (std::getline(wss, segment, L';'))
        {
            if (!segment.empty())
                appendUniqueDirectory(dirs, fs::path(segment));
        }
    }
#else
    appendUniqueDirectory(dirs, fs::path("/opt/homebrew/bin"));
    appendUniqueDirectory(dirs, fs::path("/usr/local/bin"));
    appendUniqueDirectory(dirs, fs::path("/opt/local/bin"));
    appendUniqueDirectory(dirs, fs::path("/usr/bin"));
    appendUniqueDirectory(dirs, fs::path("/Library/Frameworks/Python.framework/Versions/Current/bin"));

    if (const char* home = std::getenv("HOME"))
    {
        appendUniqueDirectory(dirs, fs::path(home) / ".local" / "bin");
        appendUniqueDirectory(dirs, fs::path(home) / "bin");
    }

    if (const char* pathEnv = std::getenv("PATH"))
    {
        std::stringstream ss(pathEnv);
        std::string segment;
        while (std::getline(ss, segment, ':'))
        {
            if (!segment.empty())
                appendUniqueDirectory(dirs, fs::path(segment));
        }
    }
#endif

    return dirs;
}

std::vector<fs::path> collectExecutableCandidates(const std::vector<fs::path>& searchDirs,
                                                  const std::vector<std::string>& names)
{
    std::vector<fs::path> candidates;

    for (const auto& dir : searchDirs)
    {
        for (const auto& name : names)
        {
            const fs::path candidate = dir / pathFromUtf8(name);
            if (!isExecutableFile(candidate))
                continue;

            std::error_code ec;
            const auto canonical = fs::weakly_canonical(candidate, ec);
            const auto key = ec ? candidate.lexically_normal() : canonical;

            bool duplicate = false;
            for (const auto& existing : candidates)
            {
                std::error_code existingEc;
                const auto existingCanon = fs::weakly_canonical(existing, existingEc);
                const auto existingKey = existingEc ? existing.lexically_normal() : existingCanon;
                if (existingKey == key)
                {
                    duplicate = true;
                    break;
                }
            }

            if (!duplicate)
                candidates.push_back(candidate);
        }
    }

    return candidates;
}

std::string resolveConfiguredPath(const std::string& configuredPath,
                                  const std::vector<fs::path>& searchDirs)
{
    if (configuredPath.empty())
        return {};

    const fs::path raw = pathFromUtf8(expandLeadingTilde(configuredPath));
    if (isExecutableFile(raw))
        return utf8FromPath(raw);

    if (!raw.has_parent_path())
    {
#if defined(_WIN32)
        const std::vector<std::string> names = {
            configuredPath,
            configuredPath + ".exe",
            configuredPath + ".cmd",
            configuredPath + ".bat"
        };
#else
        const std::vector<std::string> names = { configuredPath };
#endif
        const auto matches = collectExecutableCandidates(searchDirs, names);
        if (!matches.empty())
            return utf8FromPath(matches.front());
    }

    return {};
}

} // namespace

ResolvedBinaries locateBinaries(const AppSettings& settings)
{
    ResolvedBinaries resolved;
    const auto searchDirs = buildSearchDirectories();
    std::vector<std::string> diagnostics;

    // 1. Resolve yt-dlp (override first, then fast non-PyInstaller auto-detect).
    if (!settings.ytdlpPath.empty())
    {
        const std::string configured = resolveConfiguredPath(settings.ytdlpPath, searchDirs);
        if (!configured.empty())
        {
            resolved.ytdlpPath = configured;
            resolved.ytdlpIsNative = isFastNonPyInstallerBinary(pathFromUtf8(configured));
        }
        else
        {
            diagnostics.push_back("Configured yt-dlp not found/executable: " + settings.ytdlpPath);
        }
    }

    if (resolved.ytdlpPath.empty())
    {
#if defined(_WIN32)
        const std::vector<std::string> ytdlpNames = { "yt-dlp.exe", "yt-dlp.cmd", "yt-dlp.bat", "yt-dlp" };
#else
        const std::vector<std::string> ytdlpNames = { "yt-dlp" };
#endif
        const auto candidates = collectExecutableCandidates(searchDirs, ytdlpNames);
        std::string fallbackPyInstaller;

        for (const auto& candidate : candidates)
        {
            if (isFastNonPyInstallerBinary(candidate))
            {
                resolved.ytdlpPath = utf8FromPath(candidate);
                resolved.ytdlpIsNative = true;
                break;
            }
            if (fallbackPyInstaller.empty())
                fallbackPyInstaller = utf8FromPath(candidate);
        }

        if (resolved.ytdlpPath.empty() && !fallbackPyInstaller.empty())
        {
            resolved.ytdlpPath = fallbackPyInstaller;
            resolved.ytdlpIsNative = false;
            diagnostics.push_back("Using PyInstaller yt-dlp binary (slower startup): " + fallbackPyInstaller);
        }
    }

    // 2. Resolve ffmpeg (override first, then priority search order).
    if (!settings.ffmpegPath.empty())
    {
        const std::string configured = resolveConfiguredPath(settings.ffmpegPath, searchDirs);
        if (!configured.empty())
            resolved.ffmpegPath = configured;
        else
            diagnostics.push_back("Configured ffmpeg not found/executable: " + settings.ffmpegPath);
    }

    if (resolved.ffmpegPath.empty())
    {
#if defined(_WIN32)
        const std::vector<std::string> ffmpegNames = { "ffmpeg.exe", "ffmpeg" };
#else
        const std::vector<std::string> ffmpegNames = { "ffmpeg" };
#endif
        const auto candidates = collectExecutableCandidates(searchDirs, ffmpegNames);
        if (!candidates.empty())
            resolved.ffmpegPath = utf8FromPath(candidates.front());
    }

    if (resolved.ytdlpPath.empty())
        diagnostics.push_back("yt-dlp executable not found. Install via Homebrew (`brew install yt-dlp`) / winget or set custom path in Settings.");
    else
        diagnostics.push_back("yt-dlp: " + resolved.ytdlpPath + (resolved.ytdlpIsNative ? " (fast native/script)" : " (bundled)"));

    if (resolved.ffmpegPath.empty())
        diagnostics.push_back("ffmpeg executable not found. Install via Homebrew (`brew install ffmpeg`) / winget or set custom path in Settings.");
    else
        diagnostics.push_back("ffmpeg: " + resolved.ffmpegPath);

    for (std::size_t i = 0; i < diagnostics.size(); ++i)
    {
        if (i > 0)
            resolved.diagnosticMessage += "; ";
        resolved.diagnosticMessage += diagnostics[i];
    }

    return resolved;
}

} // namespace yt2mp3
