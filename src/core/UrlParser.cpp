#include "core/UrlParser.h"

#include <algorithm>
#include <cctype>
#include <string_view>

namespace yt2mp3
{

namespace
{

constexpr std::size_t kYouTubeVideoIdLength = 11;

std::string_view trimWhitespace(std::string_view sv) noexcept
{
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())) != 0)
        sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())) != 0)
        sv.remove_suffix(1);
    return sv;
}

bool equalsIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept
{
    if (a.size() != b.size())
        return false;

    for (std::size_t i = 0; i < a.size(); ++i)
    {
        const auto ca = static_cast<unsigned char>(a[i]);
        const auto cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb))
            return false;
    }
    return true;
}

bool startsWith(std::string_view sv, std::string_view prefix) noexcept
{
    return sv.size() >= prefix.size() && sv.substr(0, prefix.size()) == prefix;
}

bool isValidVideoIdChar(char ch) noexcept
{
    const auto u = static_cast<unsigned char>(ch);
    return (u >= 'A' && u <= 'Z')
        || (u >= 'a' && u <= 'z')
        || (u >= '0' && u <= '9')
        || ch == '-'
        || ch == '_';
}

bool isValidVideoId(std::string_view candidate) noexcept
{
    if (candidate.size() != kYouTubeVideoIdLength)
        return false;

    for (char ch : candidate)
    {
        if (!isValidVideoIdChar(ch))
            return false;
    }
    return true;
}

std::string_view stripPortIfValid(std::string_view authority) noexcept
{
    const auto colonPos = authority.find(':');
    if (colonPos == std::string_view::npos)
        return authority;

    const auto port = authority.substr(colonPos + 1);
    if (port.empty())
        return {};

    for (char ch : port)
    {
        if (std::isdigit(static_cast<unsigned char>(ch)) == 0)
            return {};
    }
    return authority.substr(0, colonPos);
}

bool isShortYouTubeHost(std::string_view host) noexcept
{
    return equalsIgnoreCaseAscii(host, "youtu.be")
        || equalsIgnoreCaseAscii(host, "www.youtu.be");
}

bool isStandardYouTubeHost(std::string_view host) noexcept
{
    return equalsIgnoreCaseAscii(host, "youtube.com")
        || equalsIgnoreCaseAscii(host, "www.youtube.com")
        || equalsIgnoreCaseAscii(host, "m.youtube.com")
        || equalsIgnoreCaseAscii(host, "music.youtube.com")
        || equalsIgnoreCaseAscii(host, "youtube-nocookie.com")
        || equalsIgnoreCaseAscii(host, "www.youtube-nocookie.com");
}

std::string_view extractWatchParamVideoId(std::string_view query) noexcept
{
    while (!query.empty())
    {
        const auto ampPos = query.find('&');
        const auto token = (ampPos == std::string_view::npos) ? query : query.substr(0, ampPos);

        const auto eqPos = token.find('=');
        if (eqPos != std::string_view::npos)
        {
            const auto key = token.substr(0, eqPos);
            const auto value = token.substr(eqPos + 1);
            if (key == "v" && isValidVideoId(value))
                return value;
        }

        if (ampPos == std::string_view::npos)
            break;
        query.remove_prefix(ampPos + 1);
    }

    return {};
}

std::string_view extractPathSegmentAfterPrefix(std::string_view path, std::string_view prefix) noexcept
{
    if (!startsWith(path, prefix))
        return {};

    auto rest = path.substr(prefix.size());
    const auto slashPos = rest.find('/');
    if (slashPos != std::string_view::npos)
    {
        // Reject paths with unexpected trailing segments beyond an optional trailing slash.
        if (slashPos + 1 < rest.size())
            return {};
        rest = rest.substr(0, slashPos);
    }

    return isValidVideoId(rest) ? rest : std::string_view{};
}

} // namespace

ParsedYouTubeUrl parseYouTubeUrl(const std::string& input)
{
    std::string_view sv = trimWhitespace(input);
    if (sv.empty())
        return {};

    // Validate optional scheme (only http:// or https:// are accepted).
    const auto schemeEnd = sv.find("://");
    if (schemeEnd != std::string_view::npos)
    {
        const auto firstDelimiter = sv.find_first_of("/?#");
        if (firstDelimiter == std::string_view::npos || schemeEnd < firstDelimiter)
        {
            const auto scheme = sv.substr(0, schemeEnd);
            if (!equalsIgnoreCaseAscii(scheme, "http") && !equalsIgnoreCaseAscii(scheme, "https"))
                return {};
            sv.remove_prefix(schemeEnd + 3);
        }
    }

    if (sv.empty())
        return {};

    // Split authority from path/query/fragment.
    const auto pathStart = sv.find_first_of("/?#");
    const auto authority = (pathStart == std::string_view::npos) ? sv : sv.substr(0, pathStart);
    if (authority.empty() || authority.find('@') != std::string_view::npos)
        return {};

    const auto host = stripPortIfValid(authority);
    if (host.empty())
        return {};

    const bool isShortHost = isShortYouTubeHost(host);
    const bool isStandardHost = !isShortHost && isStandardYouTubeHost(host);
    if (!isShortHost && !isStandardHost)
        return {};

    if (pathStart == std::string_view::npos)
        return {};

    // Strip URL fragment (#...) before splitting path and query.
    auto rest = sv.substr(pathStart);
    const auto hashPos = rest.find('#');
    if (hashPos != std::string_view::npos)
        rest = rest.substr(0, hashPos);

    const auto queryPos = rest.find('?');
    const auto path = (queryPos == std::string_view::npos) ? rest : rest.substr(0, queryPos);
    const auto query = (queryPos == std::string_view::npos) ? std::string_view{} : rest.substr(queryPos + 1);

    std::string_view videoId;
    if (isShortHost)
    {
        videoId = extractPathSegmentAfterPrefix(path, "/");
    }
    else
    {
        if (path == "/watch" || path == "/watch/")
        {
            videoId = extractWatchParamVideoId(query);
        }
        else
        {
            static constexpr std::string_view kPathPrefixes[] = {
                "/shorts/",
                "/live/",
                "/embed/",
                "/v/"
            };

            for (const auto prefix : kPathPrefixes)
            {
                videoId = extractPathSegmentAfterPrefix(path, prefix);
                if (!videoId.empty())
                    break;
            }
        }
    }

    if (!isValidVideoId(videoId))
        return {};

    ParsedYouTubeUrl result;
    result.valid = true;
    result.videoId.assign(videoId);
    result.canonicalUrl = "https://www.youtube.com/watch?v=" + result.videoId;
    return result;
}

} // namespace yt2mp3
