#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "core/CacheManager.h"
#include "core/PathUtils.h"
#include "core/TrackRecord.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

namespace
{

class TempDirGuard
{
public:
    TempDirGuard()
    {
        const auto nowTicks = std::chrono::steady_clock::now().time_since_epoch().count();
        std::random_device rd;
        const auto randVal = static_cast<std::uint64_t>(rd());
        path = std::filesystem::temp_directory_path()
             / ("yt2mp3_test_" + std::to_string(nowTicks) + "_" + std::to_string(randVal));
        std::filesystem::create_directories(path);
    }

    ~TempDirGuard()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }

    TempDirGuard(const TempDirGuard&) = delete;
    TempDirGuard& operator=(const TempDirGuard&) = delete;

    std::filesystem::path path;
};

void writeDummyFile(const std::filesystem::path& filePath, const std::string& payload)
{
    std::filesystem::create_directories(filePath.parent_path());
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    REQUIRE(out.is_open());
    out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    out.close();
}

void writeDummyFileUtf8(const std::string& utf8Path, const std::string& payload)
{
    writeDummyFile(yt2mp3::pathFromUtf8(utf8Path), payload);
}

std::string readFileBytesUtf8(const std::string& utf8Path)
{
    auto in = yt2mp3::openInputFile(utf8Path, std::ios::binary);
    REQUIRE(in.is_open());
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::vector<yt2mp3::PeakPair> makeTestPeaks(float scale = 1.0f)
{
    std::vector<yt2mp3::PeakPair> peaks(yt2mp3::kWaveformBins);
    for (std::size_t i = 0; i < peaks.size(); ++i)
    {
        const float v = (static_cast<float>((i % 100) + 1) / 100.0f) * 0.9f * scale;
        peaks[i] = yt2mp3::PeakPair{ -v, v };
    }
    return peaks;
}

} // namespace

TEST_CASE("CacheManager persists .peaks binary cache (16,384 bytes) and index.json under < 30 ms", "[CacheManager][benchmark]")
{
    TempDirGuard tempDir;
    const auto cacheDir = tempDir.path / "cache";
    const auto settingsFile = tempDir.path / "settings.json";
    const std::string cacheDirUtf8 = yt2mp3::utf8FromPath(cacheDir);
    const std::string settingsUtf8 = yt2mp3::utf8FromPath(settingsFile);

    const auto expectedPeaks = makeTestPeaks();
    const std::string fakeMp3Bytes = "ID3-FAKE-MP3-PAYLOAD-FOR-ATOMIC-RENAME-TEST";

    yt2mp3::TrackRecord committed;
    {
        yt2mp3::CacheManager manager(cacheDirUtf8, settingsUtf8);

        const std::string tempMp3 = manager.makeTempMp3Path("dQw4w9WgXcQ");
        writeDummyFileUtf8(tempMp3, fakeMp3Bytes);

        yt2mp3::TrackRecord draft;
        draft.videoId = "dQw4w9WgXcQ";
        draft.sourceUrl = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
        draft.title = "Test Track";
        draft.bpm = 140.0;
        draft.keyStandard = "Am";
        draft.keyCamelot = "8A";
        draft.durationSeconds = 212.5;
        draft.lastAccessedEpochMs = 1000000;

        committed = manager.commitTrack(draft, tempMp3, expectedPeaks);
        REQUIRE(committed.isValid());
        CHECK_FALSE(std::filesystem::exists(yt2mp3::pathFromUtf8(tempMp3)));
        REQUIRE(std::filesystem::exists(yt2mp3::pathFromUtf8(committed.mp3Path)));
        CHECK(readFileBytesUtf8(committed.mp3Path) == fakeMp3Bytes);

        const auto peaksFsPath = yt2mp3::pathFromUtf8(committed.peaksPath);
        REQUIRE(std::filesystem::exists(peaksFsPath));
        CHECK(std::filesystem::file_size(peaksFsPath) == yt2mp3::kWaveformBins * sizeof(yt2mp3::PeakPair));
        CHECK(std::filesystem::file_size(peaksFsPath) == 16384);
        CHECK(std::filesystem::exists(cacheDir / "index.json"));
    }

    // Reload from disk in a fresh CacheManager instance and benchmark cache-hit lookup + .peaks load.
    yt2mp3::CacheManager reloaded(cacheDirUtf8, settingsUtf8);

    const auto start = std::chrono::steady_clock::now();
    const auto found = reloaded.findByVideoId("dQw4w9WgXcQ");
    REQUIRE(found.has_value());

    std::vector<yt2mp3::PeakPair> loadedPeaks;
    const bool peaksOk = reloaded.loadPeaks(found->peaksPath, loadedPeaks);
    const auto end = std::chrono::steady_clock::now();

    const double lookupMs = std::chrono::duration<double, std::milli>(end - start).count();
    INFO("Cache-hit lookup + .peaks load took " << lookupMs << " ms");

    REQUIRE(peaksOk);
    CHECK(lookupMs < 30.0);
    CHECK(found->videoId == "dQw4w9WgXcQ");
    CHECK(found->title == "Test Track");
    CHECK(found->bpm == Catch::Approx(140.0));
    CHECK(found->keyStandard == "Am");
    CHECK(found->keyCamelot == "8A");
    CHECK(found->mp3Path == committed.mp3Path);
    CHECK(loadedPeaks == expectedPeaks);
}

TEST_CASE("CacheManager atomically renames MP3 on BPM multiplier (div2 / x2) updates and fires PreFileMutationCallback", "[CacheManager]")
{
    TempDirGuard tempDir;
    const auto cacheDir = tempDir.path / "cache";
    const auto settingsFile = tempDir.path / "settings.json";

    yt2mp3::CacheManager manager(yt2mp3::utf8FromPath(cacheDir), yt2mp3::utf8FromPath(settingsFile));
    std::vector<std::string> mutatedPaths;
    manager.setPreFileMutationCallback([&mutatedPaths](const std::string& p)
    {
        mutatedPaths.push_back(p);
    });

    const std::string tempMp3 = manager.makeTempMp3Path("abc12345678");
    writeDummyFileUtf8(tempMp3, "MP3DATA");

    yt2mp3::TrackRecord draft;
    draft.videoId = "abc12345678";
    draft.title = "Night Drive";
    draft.bpm = 140.0;
    draft.keyStandard = "Em";
    draft.keyCamelot = "9A";
    draft.durationSeconds = 180.0;

    const auto initial = manager.commitTrack(draft, tempMp3, makeTestPeaks());
    REQUIRE(std::filesystem::exists(yt2mp3::pathFromUtf8(initial.mp3Path)));

    const auto halved = manager.renameTrackForUpdatedBpm("abc12345678", 70.0);
    REQUIRE(halved.has_value());
    CHECK(halved->bpm == Catch::Approx(70.0));
    CHECK(halved->mp3Path != initial.mp3Path);
    CHECK_FALSE(std::filesystem::exists(yt2mp3::pathFromUtf8(initial.mp3Path)));
    CHECK(std::filesystem::exists(yt2mp3::pathFromUtf8(halved->mp3Path)));
    CHECK(halved->mp3Path.find("70BPM") != std::string::npos);
    REQUIRE(mutatedPaths.size() == 1);
    CHECK(mutatedPaths[0] == initial.mp3Path);

    const auto doubled = manager.renameTrackForUpdatedBpm("abc12345678", 140.0);
    REQUIRE(doubled.has_value());
    CHECK(doubled->bpm == Catch::Approx(140.0));
    CHECK_FALSE(std::filesystem::exists(yt2mp3::pathFromUtf8(halved->mp3Path)));
    CHECK(std::filesystem::exists(yt2mp3::pathFromUtf8(doubled->mp3Path)));
    CHECK(doubled->mp3Path.find("140BPM") != std::string::npos);
    REQUIRE(mutatedPaths.size() == 2);
    CHECK(mutatedPaths[1] == halved->mp3Path);
}

TEST_CASE("CacheManager enforces max 10 recent tracks ordered newest first and persists settings", "[CacheManager]")
{
    TempDirGuard tempDir;
    const auto cacheDir = tempDir.path / "cache";
    const auto settingsFile = tempDir.path / "settings.json";
    const std::string cacheDirUtf8 = yt2mp3::utf8FromPath(cacheDir);

    yt2mp3::CacheManager manager(cacheDirUtf8, yt2mp3::utf8FromPath(settingsFile));

    for (int i = 0; i < 12; ++i)
    {
        const std::string vid = "vid_" + std::to_string(1000000 + i);
        const std::string tempMp3 = manager.makeTempMp3Path(vid);
        writeDummyFileUtf8(tempMp3, "MP3_" + std::to_string(i));

        yt2mp3::TrackRecord draft;
        draft.videoId = vid;
        draft.title = "Track " + std::to_string(i);
        draft.bpm = 120.0 + i;
        draft.keyStandard = "C";
        draft.keyCamelot = "8B";
        draft.lastAccessedEpochMs = 1000 + static_cast<std::int64_t>(i) * 100;

        manager.commitTrack(draft, tempMp3, makeTestPeaks());
    }

    const auto recent = manager.getRecentTracks();
    REQUIRE(recent.size() == yt2mp3::kMaxHistoryItems);
    REQUIRE(recent.size() <= 10);

    for (std::size_t i = 1; i < recent.size(); ++i)
        CHECK(recent[i - 1].lastAccessedEpochMs >= recent[i].lastAccessedEpochMs);

    CHECK(recent.front().videoId == "vid_1000011");

    // Touching an older track bumps it to the front of recent history.
    manager.touchTrack("vid_1000000");
    const auto afterTouch = manager.getRecentTracks();
    REQUIRE(afterTouch.size() == yt2mp3::kMaxHistoryItems);
    CHECK(afterTouch.front().videoId == "vid_1000000");

    // Committing two distinct videoIds with identical metadata avoids overwriting existing MP3.
    const std::string tempA = manager.makeTempMp3Path("dupA_123456");
    const std::string tempB = manager.makeTempMp3Path("dupB_123456");
    writeDummyFileUtf8(tempA, "PAYLOAD_A");
    writeDummyFileUtf8(tempB, "PAYLOAD_B");

    yt2mp3::TrackRecord dupA;
    dupA.videoId = "dupA_123456";
    dupA.title = "Same Song";
    dupA.bpm = 128.0;
    dupA.keyStandard = "Am";
    dupA.keyCamelot = "8A";

    yt2mp3::TrackRecord dupB = dupA;
    dupB.videoId = "dupB_123456";

    const auto committedA = manager.commitTrack(dupA, tempA, makeTestPeaks());
    const auto committedB = manager.commitTrack(dupB, tempB, makeTestPeaks());
    CHECK(committedA.mp3Path != committedB.mp3Path);
    CHECK(readFileBytesUtf8(committedA.mp3Path) == "PAYLOAD_A");
    CHECK(readFileBytesUtf8(committedB.mp3Path) == "PAYLOAD_B");

    yt2mp3::AppSettings s;
    s.cacheDirectory = cacheDirUtf8;
    s.ytdlpPath = "/opt/homebrew/bin/yt-dlp";
    s.ffmpegPath = "/opt/homebrew/bin/ffmpeg";
    REQUIRE(manager.saveSettings(s));

    const auto loadedSettings = manager.loadSettings();
    CHECK(loadedSettings == s);
}

TEST_CASE("PathUtils and CacheManager roundtrip UTF-8 Vietnamese paths cleanly", "[CacheManager][PathUtils]")
{
    const std::string utf8Subdir = "Lạc Trôi - Sơn Tùng M-TP (🎧)";
    const auto roundtripPath = yt2mp3::pathFromUtf8(utf8Subdir);
    CHECK(yt2mp3::utf8FromPath(roundtripPath) == utf8Subdir);

    TempDirGuard tempDir;
    const auto utf8CacheDir = tempDir.path / yt2mp3::pathFromUtf8("Nhạc_Lạc Trôi_Cache");
    const auto utf8SettingsFile = utf8CacheDir / yt2mp3::pathFromUtf8("cấu_hình.json");
    const std::string cacheDirUtf8 = yt2mp3::utf8FromPath(utf8CacheDir);
    const std::string settingsUtf8 = yt2mp3::utf8FromPath(utf8SettingsFile);

    const auto peaks = makeTestPeaks(0.75f);
    yt2mp3::TrackRecord committed;
    {
        yt2mp3::CacheManager manager(cacheDirUtf8, settingsUtf8);
        const std::string tempMp3 = manager.makeTempMp3Path("Llw9Q6akRo4");
        writeDummyFileUtf8(tempMp3, "VIETNAMESE-UTF8-MP3-DATA");

        yt2mp3::TrackRecord draft;
        draft.videoId = "Llw9Q6akRo4";
        draft.sourceUrl = "https://www.youtube.com/watch?v=Llw9Q6akRo4";
        draft.title = "Lạc Trôi";
        draft.bpm = 136.0;
        draft.keyStandard = "Fm";
        draft.keyCamelot = "4A";
        draft.durationSeconds = 233.0;

        committed = manager.commitTrack(draft, tempMp3, peaks);
        REQUIRE(committed.isValid());
        CHECK(committed.mp3Path.find("Lạc_Trôi_136BPM_4A_Fm.mp3") != std::string::npos);
        CHECK(std::filesystem::exists(yt2mp3::pathFromUtf8(committed.mp3Path)));
        CHECK(readFileBytesUtf8(committed.mp3Path) == "VIETNAMESE-UTF8-MP3-DATA");
    }

    yt2mp3::CacheManager reloaded(cacheDirUtf8, settingsUtf8);
    const auto found = reloaded.findByVideoId("Llw9Q6akRo4");
    REQUIRE(found.has_value());
    CHECK(found->title == "Lạc Trôi");
    CHECK(found->mp3Path == committed.mp3Path);

    std::vector<yt2mp3::PeakPair> loadedPeaks;
    REQUIRE(reloaded.loadPeaks(found->peaksPath, loadedPeaks));
    CHECK(loadedPeaks == peaks);

    const auto renamed = reloaded.renameTrackForUpdatedBpm("Llw9Q6akRo4", 68.0);
    REQUIRE(renamed.has_value());
    CHECK(renamed->mp3Path.find("Lạc_Trôi_68BPM_4A_Fm.mp3") != std::string::npos);
    CHECK(std::filesystem::exists(yt2mp3::pathFromUtf8(renamed->mp3Path)));
    CHECK_FALSE(std::filesystem::exists(yt2mp3::pathFromUtf8(committed.mp3Path)));
}
