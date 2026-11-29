#include "core/DownloadService.h"
#include "core/PathUtils.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string_view>
#include <thread>

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
#else
    #include <fcntl.h>
    #include <poll.h>
    #include <signal.h>
    #include <sys/wait.h>
    #include <unistd.h>
#endif

namespace yt2mp3
{

namespace
{

namespace fs = std::filesystem;

constexpr std::size_t kMaxStderrBytes = 16384;

void appendCappedStderr(std::string& dest, const char* data, std::size_t len)
{
    if (len == 0 || dest.size() >= kMaxStderrBytes)
        return;

    const std::size_t room = kMaxStderrBytes - dest.size();
    dest.append(data, std::min(len, room));
}

void removeFileQuietly(const std::string& path) noexcept
{
    if (path.empty())
        return;
    std::error_code ec;
    fs::remove(pathFromUtf8(path), ec);
}

bool tryParseYtDlpProgressPercent(std::string_view line, float& outProgress01) noexcept
{
    const auto downloadPos = line.find("[download]");
    if (downloadPos == std::string_view::npos)
        return false;

    const auto pctPos = line.find('%', downloadPos);
    if (pctPos == std::string_view::npos || pctPos == 0)
        return false;

    std::size_t numEnd = pctPos;
    while (numEnd > downloadPos && std::isspace(static_cast<unsigned char>(line[numEnd - 1])) != 0)
        --numEnd;

    std::size_t numStart = numEnd;
    while (numStart > downloadPos)
    {
        const char ch = line[numStart - 1];
        if ((ch >= '0' && ch <= '9') || ch == '.')
            --numStart;
        else
            break;
    }

    if (numStart >= numEnd)
        return false;

    std::array<char, 32> buf {};
    const std::size_t len = std::min(numEnd - numStart, buf.size() - 1);
    std::memcpy(buf.data(), line.data() + numStart, len);
    buf[len] = '\0';

    char* endPtr = nullptr;
    const double pct = std::strtod(buf.data(), &endPtr);
    if (endPtr == buf.data() || pct < 0.0 || pct > 100.0)
        return false;

    outProgress01 = static_cast<float>(std::clamp(pct / 100.0, 0.0, 1.0));
    return true;
}

class ProgressLineScanner
{
public:
    void feed(const char* data,
              std::size_t len,
              const std::function<void(float, const std::string&)>& onProgress)
    {
        if (!onProgress || len == 0)
            return;

        for (std::size_t i = 0; i < len; ++i)
        {
            const char ch = data[i];
            if (ch == '\n' || ch == '\r')
            {
                if (!line_.empty())
                {
                    float pct = 0.0f;
                    if (tryParseYtDlpProgressPercent(line_, pct) && pct > lastReportedPct_)
                    {
                        lastReportedPct_ = pct;
                        const int displayPct = static_cast<int>(pct * 100.0f + 0.5f);
                        onProgress(pct, "Downloading (" + std::to_string(displayPct) + "%)...");
                    }
                    line_.clear();
                }
            }
            else if (line_.size() < 512)
            {
                line_.push_back(ch);
            }
        }
    }

private:
    std::string line_;
    float lastReportedPct_ = -1.0f;
};

struct PcmByteAccumulator
{
    std::array<std::uint8_t, sizeof(float)> remainder {};
    std::size_t remainderLen = 0;

    void append(const std::uint8_t* bytes, std::size_t count, std::vector<float>& outSamples)
    {
        if (count == 0)
            return;

        std::size_t offset = 0;
        if (remainderLen > 0)
        {
            const std::size_t needed = sizeof(float) - remainderLen;
            const std::size_t take = std::min(needed, count);
            std::memcpy(remainder.data() + remainderLen, bytes, take);
            remainderLen += take;
            offset += take;

            if (remainderLen == sizeof(float))
            {
                float sample = 0.0f;
                std::memcpy(&sample, remainder.data(), sizeof(float));
                outSamples.push_back(sample);
                remainderLen = 0;
            }
        }

        const std::size_t remaining = count - offset;
        const std::size_t fullFloats = remaining / sizeof(float);
        if (fullFloats > 0)
        {
            const std::size_t oldSize = outSamples.size();
            outSamples.resize(oldSize + fullFloats);
            std::memcpy(outSamples.data() + oldSize, bytes + offset, fullFloats * sizeof(float));
            offset += fullFloats * sizeof(float);
        }

        const std::size_t leftover = count - offset;
        if (leftover > 0)
        {
            std::memcpy(remainder.data(), bytes + offset, leftover);
            remainderLen = leftover;
        }
    }
};

std::string parseOEmbedJsonTitle(const juce::String& jsonText)
{
    if (jsonText.isEmpty())
        return {};

    const juce::var parsed = juce::JSON::parse(jsonText);
    if (auto* obj = parsed.getDynamicObject())
    {
        const juce::String title = obj->getProperty("title").toString().trim();
        if (title.isNotEmpty())
            return title.toStdString();
    }
    return {};
}

juce::URL buildOEmbedUrl(const std::string& canonicalUrl)
{
    return juce::URL("https://www.youtube.com/oembed")
        .withParameter("url", juce::String(canonicalUrl))
        .withParameter("format", "json");
}

#if defined(_WIN32)

bool endsWithIgnoreCaseAscii(std::string_view s, std::string_view suffix) noexcept
{
    if (s.size() < suffix.size())
        return false;

    const std::size_t offset = s.size() - suffix.size();
    for (std::size_t i = 0; i < suffix.size(); ++i)
    {
        const auto ca = static_cast<unsigned char>(s[offset + i]);
        const auto cb = static_cast<unsigned char>(suffix[i]);
        if (std::tolower(ca) != std::tolower(cb))
            return false;
    }
    return true;
}

bool isBatchScriptPath(std::string_view path) noexcept
{
    return endsWithIgnoreCaseAscii(path, ".cmd")
        || endsWithIgnoreCaseAscii(path, ".bat");
}

std::wstring quoteWindowsArg(const std::wstring& arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"&|<>^()%!") == std::wstring::npos)
        return arg;

    std::wstring out = L"\"";
    for (auto it = arg.begin();; ++it)
    {
        std::size_t backslashes = 0;
        while (it != arg.end() && *it == L'\\')
        {
            ++it;
            ++backslashes;
        }

        if (it == arg.end())
        {
            out.append(backslashes * 2, L'\\');
            break;
        }

        if (*it == L'"')
        {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        }
        else
        {
            out.append(backslashes, L'\\');
            out.push_back(*it);
        }
    }
    out.push_back(L'"');
    return out;
}

std::wstring buildWindowsCmdLine(const std::vector<std::string>& args)
{
    std::wstring cmdLine;
    for (std::size_t i = 0; i < args.size(); ++i)
    {
        if (i > 0)
            cmdLine.push_back(L' ');
        cmdLine += quoteWindowsArg(wideFromUtf8(args[i]));
    }
    return cmdLine;
}

std::wstring buildWindowsYtDlpCmdLine(const std::vector<std::string>& args)
{
    if (!args.empty() && isBatchScriptPath(args.front()))
    {
        const wchar_t* comspec = _wgetenv(L"ComSpec");
        const std::wstring cmdExe = (comspec != nullptr && *comspec != L'\0') ? std::wstring(comspec) : L"cmd.exe";
        const std::wstring inner = buildWindowsCmdLine(args);
        return quoteWindowsArg(cmdExe) + L" /d /c \"" + inner + L"\"";
    }

    return buildWindowsCmdLine(args);
}

#else

void closeFdQuietly(int& fd) noexcept
{
    if (fd >= 0)
    {
        ::close(fd);
        fd = -1;
    }
}

bool setFdCloExec(int fd) noexcept
{
    const int flags = ::fcntl(fd, F_GETFD);
    if (flags < 0)
        return false;
    return ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0;
}

bool setFdNonBlocking(int fd) noexcept
{
    const int flags = ::fcntl(fd, F_GETFL);
    if (flags < 0)
        return false;
    return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

bool createCloExecPipe(int fds[2]) noexcept
{
    fds[0] = -1;
    fds[1] = -1;
    if (::pipe(fds) != 0)
        return false;
    if (!setFdCloExec(fds[0]) || !setFdCloExec(fds[1]))
    {
        closeFdQuietly(fds[0]);
        closeFdQuietly(fds[1]);
        return false;
    }
    return true;
}

int dup2Retry(int oldFd, int newFd) noexcept
{
    int rc = -1;
    do
    {
        rc = ::dup2(oldFd, newFd);
    } while (rc == -1 && errno == EINTR);
    return rc;
}

int waitpidRetry(pid_t pid, int* statusOut) noexcept
{
    if (pid <= 0)
        return -1;
    int status = 0;
    pid_t res = -1;
    do
    {
        res = ::waitpid(pid, &status, 0);
    } while (res == -1 && errno == EINTR);

    if (statusOut != nullptr)
        *statusOut = status;
    return (res == pid) ? 0 : -1;
}

bool isSuccessExitStatus(int status) noexcept
{
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

std::string describeExitStatus(int status)
{
    if (WIFEXITED(status))
        return "exit code " + std::to_string(WEXITSTATUS(status));
    if (WIFSIGNALED(status))
        return "signal " + std::to_string(WTERMSIG(status));
    return "unknown status";
}

#endif

} // namespace

DownloadService::DownloadService() = default;

DownloadService::~DownloadService()
{
    requestCancel();
}

bool DownloadService::isCancelRequested() const noexcept
{
    return cancelRequested_.load(std::memory_order_acquire);
}

bool DownloadService::isActive() const noexcept
{
    return active_.load(std::memory_order_acquire);
}

void DownloadService::cancelActiveWebStream()
{
    std::lock_guard<std::mutex> lock(webMutex_);
    if (activeWebStream_ != nullptr)
        activeWebStream_->cancel();
}

void DownloadService::cleanupActiveTempFileLocked()
{
    if (!activeTempMp3Path_.empty())
        removeFileQuietly(activeTempMp3Path_);
}

void DownloadService::requestCancel()
{
    cancelRequested_.store(true, std::memory_order_release);
    cancelActiveWebStream();

    std::lock_guard<std::mutex> lock(procMutex_);
#if defined(_WIN32)
    if (jobHandle_ != nullptr)
    {
        TerminateJobObject(static_cast<HANDLE>(jobHandle_), 1);
        CloseHandle(static_cast<HANDLE>(jobHandle_));
        jobHandle_ = nullptr;
    }
    if (ytdlpProcessHandle_ != nullptr)
        TerminateProcess(static_cast<HANDLE>(ytdlpProcessHandle_), 1);
    if (ffmpegProcessHandle_ != nullptr)
        TerminateProcess(static_cast<HANDLE>(ffmpegProcessHandle_), 1);
#else
    if (ytdlpPid_ > 0)
        ::kill(ytdlpPid_, SIGKILL);
    if (ffmpegPid_ > 0)
        ::kill(ffmpegPid_, SIGKILL);

    if (cancelWriteFd_ >= 0)
    {
        const char wakeByte = 1;
        const auto written = ::write(cancelWriteFd_, &wakeByte, 1);
        (void)written;
    }
    cleanupActiveTempFileLocked();
#endif
}

std::string DownloadService::fetchOEmbedTitle(const std::string& canonicalUrl,
                                              int timeoutMs,
                                              bool* outCancelled)
{
    if (outCancelled != nullptr)
        *outCancelled = false;

    if (canonicalUrl.empty())
        return {};

    const juce::URL url = buildOEmbedUrl(canonicalUrl);
    juce::WebInputStream stream(url, false);
    stream.withConnectionTimeout(std::max(500, timeoutMs));
    stream.withNumRedirectsToFollow(3);

    if (!stream.connect(nullptr))
        return {};

    if (stream.getStatusCode() != 200)
        return {};

    const juce::String body = stream.readEntireStreamAsString();
    return parseOEmbedJsonTitle(body);
}

std::string DownloadService::fetchOEmbedTitleInterruptible(const std::string& canonicalUrl,
                                                         int timeoutMs)
{
    if (canonicalUrl.empty() || isCancelRequested())
        return {};

    const juce::URL url = buildOEmbedUrl(canonicalUrl);
    juce::WebInputStream stream(url, false);
    stream.withConnectionTimeout(std::max(500, timeoutMs));
    stream.withNumRedirectsToFollow(3);

    {
        std::lock_guard<std::mutex> lock(webMutex_);
        if (isCancelRequested())
            return {};
        activeWebStream_ = &stream;
    }

    struct StreamClearGuard
    {
        std::mutex& m;
        juce::WebInputStream*& ptr;
        ~StreamClearGuard()
        {
            std::lock_guard<std::mutex> lock(m);
            ptr = nullptr;
        }
    } guard { webMutex_, activeWebStream_ };

    if (!stream.connect(nullptr))
        return {};

    if (isCancelRequested() || stream.getStatusCode() != 200)
        return {};

    const juce::String body = stream.readEntireStreamAsString();
    if (isCancelRequested())
        return {};

    return parseOEmbedJsonTitle(body);
}

DownloadResult DownloadService::downloadSinglePass(const DownloadRequest& request,
                                                   const DownloadCallbacks& callbacks)
{
    DownloadResult result;
    const auto startClock = std::chrono::steady_clock::now();

    if (request.canonicalUrl.empty() || request.tempMp3Path.empty()
        || request.ytdlpPath.empty() || request.ffmpegPath.empty())
    {
        result.errorMessage = "Invalid download request: missing URL, output path, or binary path.";
        return result;
    }

    cancelRequested_.store(false, std::memory_order_release);
    active_.store(true, std::memory_order_release);

    struct ActiveGuard
    {
        std::atomic<bool>& flag;
        ~ActiveGuard() { flag.store(false, std::memory_order_release); }
    } activeGuard { active_ };

    // Remove any stale temp file before starting ffmpeg.
    removeFileQuietly(request.tempMp3Path);

    std::mutex titleMutex;
    std::string oembedTitle;
    double oembedMs = 0.0;

    std::thread oembedThread([this, &request, &callbacks, &titleMutex, &oembedTitle, &oembedMs, startClock]()
    {
        const std::string title = fetchOEmbedTitleInterruptible(request.canonicalUrl, request.oembedTimeoutMs);
        const auto elapsed = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - startClock).count();

        if (!title.empty() && !isCancelRequested())
        {
            {
                std::lock_guard<std::mutex> lock(titleMutex);
                oembedTitle = title;
                oembedMs = elapsed;
            }
            if (callbacks.onTitleReady)
                callbacks.onTitleReady(title);
        }
    });

    const std::vector<std::string> ytdlpArgs = {
        request.ytdlpPath,
        "--no-playlist",
        "--no-part",
        "--no-mtime",
        "--concurrent-fragments", "4",
        "-f", "bestaudio[ext=m4a]/bestaudio",
        "-o", "-",
        request.canonicalUrl
    };

    const std::vector<std::string> ffmpegArgs = {
        request.ffmpegPath,
        "-y",
        "-hide_banner",
        "-loglevel", "error",
        "-i", "pipe:0",
        "-map", "0:a",
        "-c:a", "libmp3lame",
        "-b:a", "320k",
        "-compression_level", "2",
        request.tempMp3Path,
        "-map", "0:a",
        "-ac", "1",
        "-ar", "22050",
        "-f", "f32le",
        "pipe:1"
    };

    std::string ytdlpStderr;
    std::string ffmpegStderr;
    bool ytdlpOk = false;
    bool ffmpegOk = false;
    std::string spawnError;

#if defined(_WIN32)
    HANDLE ytToFfRead = nullptr;
    HANDLE ytToFfWrite = nullptr;
    HANDLE ytErrRead = nullptr;
    HANDLE ytErrWrite = nullptr;
    HANDLE ffOutRead = nullptr;
    HANDLE ffOutWrite = nullptr;
    HANDLE ffErrRead = nullptr;
    HANDLE ffErrWrite = nullptr;
    HANDLE ytStdinNull = nullptr;

    auto closeHandleQuietly = [](HANDLE& h)
    {
        if (h != nullptr && h != INVALID_HANDLE_VALUE)
        {
            CloseHandle(h);
            h = nullptr;
        }
    };

    SECURITY_ATTRIBUTES sa {};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = nullptr;
    sa.bInheritHandle = TRUE;

    // Create pipes non-inheritable by default, then enable inheritance per child
    // so neither child holds onto the other child's pipe ends.
    const bool pipesCreated =
        CreatePipe(&ytToFfRead, &ytToFfWrite, &sa, 0)
        && CreatePipe(&ytErrRead, &ytErrWrite, &sa, 0)
        && CreatePipe(&ffOutRead, &ffOutWrite, &sa, 0)
        && CreatePipe(&ffErrRead, &ffErrWrite, &sa, 0)
        && SetHandleInformation(ytToFfRead, HANDLE_FLAG_INHERIT, 0)
        && SetHandleInformation(ytToFfWrite, HANDLE_FLAG_INHERIT, 0)
        && SetHandleInformation(ytErrRead, HANDLE_FLAG_INHERIT, 0)
        && SetHandleInformation(ytErrWrite, HANDLE_FLAG_INHERIT, 0)
        && SetHandleInformation(ffOutRead, HANDLE_FLAG_INHERIT, 0)
        && SetHandleInformation(ffOutWrite, HANDLE_FLAG_INHERIT, 0)
        && SetHandleInformation(ffErrRead, HANDLE_FLAG_INHERIT, 0)
        && SetHandleInformation(ffErrWrite, HANDLE_FLAG_INHERIT, 0);

    if (!pipesCreated)
    {
        spawnError = "Failed to create Windows OS pipes.";
        closeHandleQuietly(ytToFfRead);
        closeHandleQuietly(ytToFfWrite);
        closeHandleQuietly(ytErrRead);
        closeHandleQuietly(ytErrWrite);
        closeHandleQuietly(ffOutRead);
        closeHandleQuietly(ffOutWrite);
        closeHandleQuietly(ffErrRead);
        closeHandleQuietly(ffErrWrite);
    }
    else
    {
        ytStdinNull = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

        HANDLE jobHandle = CreateJobObjectW(nullptr, nullptr);
        if (jobHandle != nullptr)
        {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli {};
            jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(jobHandle, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
        }

        std::wstring ytdlpCmd = buildWindowsYtDlpCmdLine(ytdlpArgs);
        std::wstring ffmpegCmd = buildWindowsCmdLine(ffmpegArgs);

        // Expose ONLY ytToFfWrite, ytErrWrite, and NUL stdin to yt-dlp.
        SetHandleInformation(ytToFfWrite, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        SetHandleInformation(ytErrWrite, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);

        STARTUPINFOW ytSi {};
        ytSi.cb = sizeof(ytSi);
        ytSi.dwFlags = STARTF_USESTDHANDLES;
        ytSi.hStdInput = (ytStdinNull != INVALID_HANDLE_VALUE) ? ytStdinNull : GetStdHandle(STD_INPUT_HANDLE);
        ytSi.hStdOutput = ytToFfWrite;
        ytSi.hStdError = ytErrWrite;

        PROCESS_INFORMATION ytPi {};
        const BOOL ytStarted = CreateProcessW(
            nullptr, ytdlpCmd.data(), nullptr, nullptr, TRUE,
            CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &ytSi, &ytPi);

        // Parent closes child-1 write handles before spawning ffmpeg.
        closeHandleQuietly(ytToFfWrite);
        closeHandleQuietly(ytErrWrite);
        if (ytStdinNull != INVALID_HANDLE_VALUE)
            closeHandleQuietly(ytStdinNull);

        PROCESS_INFORMATION ffPi {};
        BOOL ffStarted = FALSE;
        if (ytStarted)
        {
            // Expose ONLY ytToFfRead, ffOutWrite, and ffErrWrite to ffmpeg.
            SetHandleInformation(ytToFfRead, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
            SetHandleInformation(ffOutWrite, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
            SetHandleInformation(ffErrWrite, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);

            STARTUPINFOW ffSi {};
            ffSi.cb = sizeof(ffSi);
            ffSi.dwFlags = STARTF_USESTDHANDLES;
            ffSi.hStdInput = ytToFfRead;
            ffSi.hStdOutput = ffOutWrite;
            ffSi.hStdError = ffErrWrite;

            ffStarted = CreateProcessW(
                nullptr, ffmpegCmd.data(), nullptr, nullptr, TRUE,
                CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &ffSi, &ffPi);
        }

        // Parent closes child-2 pipe ends immediately.
        closeHandleQuietly(ytToFfRead);
        closeHandleQuietly(ffOutWrite);
        closeHandleQuietly(ffErrWrite);

        if (!ytStarted || !ffStarted)
        {
            spawnError = !ytStarted ? "Failed to launch yt-dlp process." : "Failed to launch ffmpeg process.";
            if (ytStarted)
            {
                TerminateProcess(ytPi.hProcess, 1);
                WaitForSingleObject(ytPi.hProcess, INFINITE);
                CloseHandle(ytPi.hProcess);
                CloseHandle(ytPi.hThread);
            }
            if (ffStarted)
            {
                TerminateProcess(ffPi.hProcess, 1);
                WaitForSingleObject(ffPi.hProcess, INFINITE);
                CloseHandle(ffPi.hProcess);
                CloseHandle(ffPi.hThread);
            }
            closeHandleQuietly(jobHandle);
            closeHandleQuietly(ytErrRead);
            closeHandleQuietly(ffOutRead);
            closeHandleQuietly(ffErrRead);
        }
        else
        {
            if (jobHandle != nullptr)
            {
                AssignProcessToJobObject(jobHandle, ytPi.hProcess);
                AssignProcessToJobObject(jobHandle, ffPi.hProcess);
            }

            {
                std::lock_guard<std::mutex> lock(procMutex_);
                jobHandle_ = jobHandle;
                ytdlpProcessHandle_ = ytPi.hProcess;
                ffmpegProcessHandle_ = ffPi.hProcess;
                activeTempMp3Path_ = request.tempMp3Path;
            }

            ResumeThread(ytPi.hThread);
            ResumeThread(ffPi.hThread);
            CloseHandle(ytPi.hThread);
            CloseHandle(ffPi.hThread);

            if (isCancelRequested())
            {
                std::lock_guard<std::mutex> lock(procMutex_);
                if (jobHandle_ != nullptr)
                {
                    TerminateJobObject(static_cast<HANDLE>(jobHandle_), 1);
                    CloseHandle(static_cast<HANDLE>(jobHandle_));
                    jobHandle_ = nullptr;
                }
                TerminateProcess(ytPi.hProcess, 1);
                TerminateProcess(ffPi.hProcess, 1);
            }

            ProgressLineScanner progressScanner;
            std::thread ytErrThread([&]()
            {
                std::array<char, 4096> buf {};
                DWORD bytesRead = 0;
                while (ReadFile(ytErrRead, buf.data(), static_cast<DWORD>(buf.size()), &bytesRead, nullptr) && bytesRead > 0)
                {
                    appendCappedStderr(ytdlpStderr, buf.data(), static_cast<std::size_t>(bytesRead));
                    progressScanner.feed(buf.data(), static_cast<std::size_t>(bytesRead), callbacks.onProgress);
                }
            });

            std::thread ffErrThread([&]()
            {
                std::array<char, 4096> buf {};
                DWORD bytesRead = 0;
                while (ReadFile(ffErrRead, buf.data(), static_cast<DWORD>(buf.size()), &bytesRead, nullptr) && bytesRead > 0)
                    appendCappedStderr(ffmpegStderr, buf.data(), static_cast<std::size_t>(bytesRead));
            });

            PcmByteAccumulator pcmAccum;
            std::array<std::uint8_t, 32768> pcmBuf {};
            DWORD pcmBytesRead = 0;
            while (!isCancelRequested()
                   && ReadFile(ffOutRead, pcmBuf.data(), static_cast<DWORD>(pcmBuf.size()), &pcmBytesRead, nullptr)
                   && pcmBytesRead > 0)
            {
                pcmAccum.append(pcmBuf.data(), static_cast<std::size_t>(pcmBytesRead), result.pcmMono22k);
            }

            if (isCancelRequested())
            {
                std::lock_guard<std::mutex> lock(procMutex_);
                if (jobHandle_ != nullptr)
                {
                    TerminateJobObject(static_cast<HANDLE>(jobHandle_), 1);
                    CloseHandle(static_cast<HANDLE>(jobHandle_));
                    jobHandle_ = nullptr;
                }
                TerminateProcess(ytPi.hProcess, 1);
                TerminateProcess(ffPi.hProcess, 1);
            }

            closeHandleQuietly(ffOutRead);
            WaitForSingleObject(ffPi.hProcess, INFINITE);
            WaitForSingleObject(ytPi.hProcess, INFINITE);

            DWORD ytCode = 1;
            DWORD ffCode = 1;
            GetExitCodeProcess(ytPi.hProcess, &ytCode);
            GetExitCodeProcess(ffPi.hProcess, &ffCode);
            ytdlpOk = (ytCode == 0);
            ffmpegOk = (ffCode == 0);

            ytErrThread.join();
            ffErrThread.join();
            closeHandleQuietly(ytErrRead);
            closeHandleQuietly(ffErrRead);

            {
                std::lock_guard<std::mutex> lock(procMutex_);
                if (jobHandle_ != nullptr)
                {
                    CloseHandle(static_cast<HANDLE>(jobHandle_));
                    jobHandle_ = nullptr;
                }
                ytdlpProcessHandle_ = nullptr;
                ffmpegProcessHandle_ = nullptr;
                activeTempMp3Path_.clear();
            }

            CloseHandle(ytPi.hProcess);
            CloseHandle(ffPi.hProcess);
        }
    }
#else
    int ytToFf[2] { -1, -1 };
    int ytErr[2] { -1, -1 };
    int ffOut[2] { -1, -1 };
    int ffErr[2] { -1, -1 };
    int cancelPipe[2] { -1, -1 };

    const bool pipesCreated = createCloExecPipe(ytToFf)
                           && createCloExecPipe(ytErr)
                           && createCloExecPipe(ffOut)
                           && createCloExecPipe(ffErr)
                           && createCloExecPipe(cancelPipe);

    if (!pipesCreated)
    {
        spawnError = "Failed to allocate OS pipes for streaming pipeline.";
        closeFdQuietly(ytToFf[0]);
        closeFdQuietly(ytToFf[1]);
        closeFdQuietly(ytErr[0]);
        closeFdQuietly(ytErr[1]);
        closeFdQuietly(ffOut[0]);
        closeFdQuietly(ffOut[1]);
        closeFdQuietly(ffErr[0]);
        closeFdQuietly(ffErr[1]);
        closeFdQuietly(cancelPipe[0]);
        closeFdQuietly(cancelPipe[1]);
    }
    else
    {
        // Prepare async-signal-safe argv arrays BEFORE fork().
        std::vector<char*> ytdlpArgv;
        ytdlpArgv.reserve(ytdlpArgs.size() + 1);
        for (const auto& s : ytdlpArgs)
            ytdlpArgv.push_back(const_cast<char*>(s.c_str()));
        ytdlpArgv.push_back(nullptr);

        std::vector<char*> ffmpegArgv;
        ffmpegArgv.reserve(ffmpegArgs.size() + 1);
        for (const auto& s : ffmpegArgs)
            ffmpegArgv.push_back(const_cast<char*>(s.c_str()));
        ffmpegArgv.push_back(nullptr);

        const char* ytdlpExecPath = request.ytdlpPath.c_str();
        const char* ffmpegExecPath = request.ffmpegPath.c_str();

        const pid_t ytdlpPid = ::fork();
        if (ytdlpPid == 0)
        {
            // Child 1: yt-dlp -> stdout is ytToFf[1], stderr is ytErr[1].
            const int devNull = ::open("/dev/null", O_RDONLY);
            if (devNull >= 0)
            {
                dup2Retry(devNull, STDIN_FILENO);
                if (devNull > STDERR_FILENO)
                    ::close(devNull);
            }
            dup2Retry(ytToFf[1], STDOUT_FILENO);
            dup2Retry(ytErr[1], STDERR_FILENO);

            for (int fd : { ytToFf[0], ytToFf[1], ytErr[0], ytErr[1], ffOut[0], ffOut[1], ffErr[0], ffErr[1], cancelPipe[0], cancelPipe[1] })
            {
                if (fd > STDERR_FILENO)
                    ::close(fd);
            }

            ::execv(ytdlpExecPath, ytdlpArgv.data());
            ::_exit(127);
        }

        pid_t ffmpegPid = -1;
        if (ytdlpPid > 0)
        {
            ffmpegPid = ::fork();
            if (ffmpegPid == 0)
            {
                // Child 2: ffmpeg -> stdin is ytToFf[0], stdout is ffOut[1], stderr is ffErr[1].
                dup2Retry(ytToFf[0], STDIN_FILENO);
                dup2Retry(ffOut[1], STDOUT_FILENO);
                dup2Retry(ffErr[1], STDERR_FILENO);

                for (int fd : { ytToFf[0], ytToFf[1], ytErr[0], ytErr[1], ffOut[0], ffOut[1], ffErr[0], ffErr[1], cancelPipe[0], cancelPipe[1] })
                {
                    if (fd > STDERR_FILENO)
                        ::close(fd);
                }

                ::execv(ffmpegExecPath, ffmpegArgv.data());
                ::_exit(127);
            }
        }

        // Parent closes intermediate pipe ends and child write ends immediately.
        closeFdQuietly(ytToFf[0]);
        closeFdQuietly(ytToFf[1]);
        closeFdQuietly(ytErr[1]);
        closeFdQuietly(ffOut[1]);
        closeFdQuietly(ffErr[1]);

        if (ytdlpPid < 0 || ffmpegPid < 0)
        {
            spawnError = (ytdlpPid < 0) ? "Failed to fork yt-dlp process." : "Failed to fork ffmpeg process.";
            if (ytdlpPid > 0)
            {
                ::kill(ytdlpPid, SIGKILL);
                waitpidRetry(ytdlpPid, nullptr);
            }
            if (ffmpegPid > 0)
            {
                ::kill(ffmpegPid, SIGKILL);
                waitpidRetry(ffmpegPid, nullptr);
            }
            closeFdQuietly(ytErr[0]);
            closeFdQuietly(ffOut[0]);
            closeFdQuietly(ffErr[0]);
            closeFdQuietly(cancelPipe[0]);
            closeFdQuietly(cancelPipe[1]);
        }
        else
        {
            setFdNonBlocking(ffOut[0]);
            setFdNonBlocking(ytErr[0]);
            setFdNonBlocking(ffErr[0]);
            setFdNonBlocking(cancelPipe[0]);
            setFdNonBlocking(cancelPipe[1]);

            {
                std::lock_guard<std::mutex> lock(procMutex_);
                ytdlpPid_ = static_cast<int>(ytdlpPid);
                ffmpegPid_ = static_cast<int>(ffmpegPid);
                cancelWriteFd_ = cancelPipe[1];
                activeTempMp3Path_ = request.tempMp3Path;

                if (isCancelRequested())
                {
                    ::kill(ytdlpPid, SIGKILL);
                    ::kill(ffmpegPid, SIGKILL);
                }
            }

            ProgressLineScanner progressScanner;
            PcmByteAccumulator pcmAccum;

            bool ffOutOpen = true;
            bool ytErrOpen = true;
            bool ffErrOpen = true;
            bool ffmpegAlreadyReaped = false;
            bool killedYtdlpEarly = false;
            int ffStatus = 0;
            int ytStatus = 0;

            std::array<std::uint8_t, 32768> readBuf {};

            while ((ffOutOpen || ytErrOpen || ffErrOpen) && !isCancelRequested())
            {
                std::array<struct pollfd, 4> pfds {};
                nfds_t nfds = 0;

                const nfds_t cancelSlot = nfds;
                pfds[nfds++] = { cancelPipe[0], POLLIN, 0 };

                const nfds_t ffOutSlot = ffOutOpen ? nfds++ : static_cast<nfds_t>(-1);
                if (ffOutOpen)
                    pfds[ffOutSlot] = { ffOut[0], POLLIN, 0 };

                const nfds_t ytErrSlot = ytErrOpen ? nfds++ : static_cast<nfds_t>(-1);
                if (ytErrOpen)
                    pfds[ytErrSlot] = { ytErr[0], POLLIN, 0 };

                const nfds_t ffErrSlot = ffErrOpen ? nfds++ : static_cast<nfds_t>(-1);
                if (ffErrOpen)
                    pfds[ffErrSlot] = { ffErr[0], POLLIN, 0 };

                const int ready = ::poll(pfds.data(), nfds, 100);
                if (ready < 0)
                {
                    if (errno == EINTR)
                        continue;
                    break;
                }

                if ((pfds[cancelSlot].revents & (POLLIN | POLLHUP)) != 0 || isCancelRequested())
                    break;

                if (ffOutOpen && (pfds[ffOutSlot].revents & (POLLIN | POLLHUP | POLLERR)) != 0)
                {
                    for (;;)
                    {
                        const ssize_t n = ::read(ffOut[0], readBuf.data(), readBuf.size());
                        if (n > 0)
                        {
                            pcmAccum.append(readBuf.data(), static_cast<std::size_t>(n), result.pcmMono22k);
                        }
                        else if (n == 0)
                        {
                            ffOutOpen = false;
                            break;
                        }
                        else
                        {
                            if (errno == EINTR)
                                continue;
                            if (errno == EAGAIN || errno == EWOULDBLOCK)
                                break;
                            ffOutOpen = false;
                            break;
                        }
                    }

                    if (!ffOutOpen && !ffmpegAlreadyReaped)
                    {
                        int ffProbeStatus = 0;
                        const pid_t exited = ::waitpid(ffmpegPid, &ffProbeStatus, WNOHANG);
                        if (exited == ffmpegPid)
                        {
                            ffmpegAlreadyReaped = true;
                            ffStatus = ffProbeStatus;
                            if (!isSuccessExitStatus(ffStatus) && !killedYtdlpEarly)
                            {
                                ::kill(ytdlpPid, SIGKILL);
                                killedYtdlpEarly = true;
                            }
                        }
                    }
                }

                if (ytErrOpen && (pfds[ytErrSlot].revents & (POLLIN | POLLHUP | POLLERR)) != 0)
                {
                    for (;;)
                    {
                        const ssize_t n = ::read(ytErr[0], readBuf.data(), readBuf.size());
                        if (n > 0)
                        {
                            const auto* chars = reinterpret_cast<const char*>(readBuf.data());
                            appendCappedStderr(ytdlpStderr, chars, static_cast<std::size_t>(n));
                            progressScanner.feed(chars, static_cast<std::size_t>(n), callbacks.onProgress);
                        }
                        else if (n == 0)
                        {
                            ytErrOpen = false;
                            break;
                        }
                        else
                        {
                            if (errno == EINTR)
                                continue;
                            if (errno == EAGAIN || errno == EWOULDBLOCK)
                                break;
                            ytErrOpen = false;
                            break;
                        }
                    }
                }

                if (ffErrOpen && (pfds[ffErrSlot].revents & (POLLIN | POLLHUP | POLLERR)) != 0)
                {
                    for (;;)
                    {
                        const ssize_t n = ::read(ffErr[0], readBuf.data(), readBuf.size());
                        if (n > 0)
                        {
                            const auto* chars = reinterpret_cast<const char*>(readBuf.data());
                            appendCappedStderr(ffmpegStderr, chars, static_cast<std::size_t>(n));
                        }
                        else if (n == 0)
                        {
                            ffErrOpen = false;
                            break;
                        }
                        else
                        {
                            if (errno == EINTR)
                                continue;
                            if (errno == EAGAIN || errno == EWOULDBLOCK)
                                break;
                            ffErrOpen = false;
                            break;
                        }
                    }
                }
            }

            {
                std::lock_guard<std::mutex> lock(procMutex_);
                cancelWriteFd_ = -1;
            }
            closeFdQuietly(cancelPipe[0]);
            closeFdQuietly(cancelPipe[1]);
            closeFdQuietly(ffOut[0]);
            closeFdQuietly(ytErr[0]);
            closeFdQuietly(ffErr[0]);

            if (isCancelRequested())
            {
                ::kill(ytdlpPid, SIGKILL);
                if (!ffmpegAlreadyReaped)
                    ::kill(ffmpegPid, SIGKILL);
            }

            if (!ffmpegAlreadyReaped)
                waitpidRetry(ffmpegPid, &ffStatus);

            waitpidRetry(ytdlpPid, &ytStatus);

            {
                std::lock_guard<std::mutex> lock(procMutex_);
                ytdlpPid_ = -1;
                ffmpegPid_ = -1;
                activeTempMp3Path_.clear();
            }

            ytdlpOk = isSuccessExitStatus(ytStatus);
            ffmpegOk = isSuccessExitStatus(ffStatus);

            if (!isCancelRequested())
            {
                if (!ytdlpOk && spawnError.empty())
                {
                    spawnError = "yt-dlp failed (" + describeExitStatus(ytStatus) + ")";
                    if (!ytdlpStderr.empty())
                        spawnError += ": " + ytdlpStderr;
                }
                else if (!ffmpegOk && spawnError.empty())
                {
                    spawnError = "ffmpeg failed (" + describeExitStatus(ffStatus) + ")";
                    if (!ffmpegStderr.empty())
                        spawnError += ": " + ffmpegStderr;
                }
            }
        }
    }
#endif

    // Ensure oEmbed thread does not outlive downloadSinglePass.
    cancelActiveWebStream();
    if (oembedThread.joinable())
        oembedThread.join();

    {
        std::lock_guard<std::mutex> lock(titleMutex);
        result.title = oembedTitle;
        result.oembedElapsedMs = oembedMs;
    }

    result.downloadElapsedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - startClock).count();

    if (isCancelRequested())
    {
        result.cancelled = true;
        result.success = false;
        result.pcmMono22k.clear();
        result.errorMessage = "Cancelled by user.";
        removeFileQuietly(request.tempMp3Path);
        return result;
    }

    const fs::path tempMp3FsPath = pathFromUtf8(request.tempMp3Path);
    std::error_code mp3Ec;
    const bool mp3Exists = fs::is_regular_file(tempMp3FsPath, mp3Ec);
    const auto mp3Size = mp3Exists ? fs::file_size(tempMp3FsPath, mp3Ec) : 0;

    if (!spawnError.empty() || !ytdlpOk || !ffmpegOk || !mp3Exists || mp3Size == 0 || result.pcmMono22k.empty())
    {
        result.success = false;
        result.pcmMono22k.clear();
        removeFileQuietly(request.tempMp3Path);

        if (!spawnError.empty())
            result.errorMessage = spawnError;
        else if (!ytdlpStderr.empty())
            result.errorMessage = "yt-dlp error: " + ytdlpStderr;
        else if (!ffmpegStderr.empty())
            result.errorMessage = "ffmpeg error: " + ffmpegStderr;
        else
            result.errorMessage = "Single-pass stream produced no audio output.";
        return result;
    }

    result.success = true;
    return result;
}

} // namespace yt2mp3
