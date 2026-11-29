#pragma once

#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
#endif

namespace yt2mp3
{

#if defined(_WIN32)
inline std::wstring wideFromUtf8(std::string_view utf8)
{
    if (utf8.empty())
        return {};

    if (utf8.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
        return {};

    const int srcLen = static_cast<int>(utf8.size());
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), srcLen, nullptr, 0);
    if (needed <= 0)
        return {};

    std::wstring wide(static_cast<std::size_t>(needed), L'\0');
    const int written = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), srcLen, wide.data(), needed);
    if (written <= 0)
        return {};

    return wide;
}

inline std::string utf8FromWide(std::wstring_view wide)
{
    if (wide.empty())
        return {};

    if (wide.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
        return {};

    const int srcLen = static_cast<int>(wide.size());
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), srcLen, nullptr, 0, nullptr, nullptr);
    if (needed <= 0)
        return {};

    std::string utf8(static_cast<std::size_t>(needed), '\0');
    const int written = WideCharToMultiByte(CP_UTF8, 0, wide.data(), srcLen, utf8.data(), needed, nullptr, nullptr);
    if (written <= 0)
        return {};

    return utf8;
}
#endif

/**
 * Converts a UTF-8 std::string_view to std::filesystem::path safely across platforms.
 * Avoids MSVC's ACP narrow-string path constructor on Windows.
 */
inline std::filesystem::path pathFromUtf8(std::string_view utf8)
{
    if (utf8.empty())
        return {};

#if defined(_WIN32)
    return std::filesystem::path(wideFromUtf8(utf8));
#else
    return std::filesystem::path(utf8);
#endif
}

/**
 * Converts a std::filesystem::path back to UTF-8 std::string safely across platforms.
 */
inline std::string utf8FromPath(const std::filesystem::path& path)
{
    if (path.empty())
        return {};

#if defined(_WIN32)
    return utf8FromWide(path.native());
#else
    return path.string();
#endif
}

inline std::filesystem::path appendPathSuffix(const std::filesystem::path& base, std::string_view utf8Suffix)
{
    std::filesystem::path result = base;
    result += pathFromUtf8(utf8Suffix);
    return result;
}

inline std::ifstream openInputFile(std::string_view utf8Path,
                                   std::ios::openmode mode = std::ios::in)
{
    return std::ifstream(pathFromUtf8(utf8Path), mode);
}

inline std::ofstream openOutputFile(std::string_view utf8Path,
                                    std::ios::openmode mode = std::ios::out)
{
    return std::ofstream(pathFromUtf8(utf8Path), mode);
}

} // namespace yt2mp3
