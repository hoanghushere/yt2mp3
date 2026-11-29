#include <catch2/catch_test_macros.hpp>

#include "core/UrlParser.h"

#include <array>
#include <chrono>
#include <string>

TEST_CASE("UrlParser extracts 11-char videoId from all supported YouTube URL formats", "[UrlParser]")
{
    SECTION("Standard youtube.com/watch?v= URLs")
    {
        const auto r1 = yt2mp3::parseYouTubeUrl("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        REQUIRE(r1.valid);
        CHECK(r1.videoId == "dQw4w9WgXcQ");
        CHECK(r1.canonicalUrl == "https://www.youtube.com/watch?v=dQw4w9WgXcQ");

        const auto r2 = yt2mp3::parseYouTubeUrl("http://youtube.com/watch?v=a1B2c3D4_e-");
        REQUIRE(r2.valid);
        CHECK(r2.videoId == "a1B2c3D4_e-");
        CHECK(r2.canonicalUrl == "https://www.youtube.com/watch?v=a1B2c3D4_e-");
    }

    SECTION("Mobile and YouTube Music URLs")
    {
        const auto mobile = yt2mp3::parseYouTubeUrl("https://m.youtube.com/watch?v=kJQP7kiw5Fk");
        REQUIRE(mobile.valid);
        CHECK(mobile.videoId == "kJQP7kiw5Fk");

        const auto music = yt2mp3::parseYouTubeUrl("https://music.youtube.com/watch?v=9bZkp7q19f0&list=RDAMVM9bZkp7q19f0");
        REQUIRE(music.valid);
        CHECK(music.videoId == "9bZkp7q19f0");
        CHECK(music.canonicalUrl == "https://www.youtube.com/watch?v=9bZkp7q19f0");
    }

    SECTION("Short youtu.be URLs with and without tracking/timestamp query params")
    {
        const auto plain = yt2mp3::parseYouTubeUrl("https://youtu.be/dQw4w9WgXcQ");
        REQUIRE(plain.valid);
        CHECK(plain.videoId == "dQw4w9WgXcQ");

        const auto withParams = yt2mp3::parseYouTubeUrl("https://youtu.be/dQw4w9WgXcQ?si=AbCdEf123456&t=42");
        REQUIRE(withParams.valid);
        CHECK(withParams.videoId == "dQw4w9WgXcQ");
        CHECK(withParams.canonicalUrl == "https://www.youtube.com/watch?v=dQw4w9WgXcQ");
    }

    SECTION("Shorts, Live, and Embed URLs")
    {
        const auto shorts = yt2mp3::parseYouTubeUrl("https://www.youtube.com/shorts/9bZkp7q19f0?feature=share");
        REQUIRE(shorts.valid);
        CHECK(shorts.videoId == "9bZkp7q19f0");

        const auto live = yt2mp3::parseYouTubeUrl("https://www.youtube.com/live/jfKfPfyJRdk?feature=shared");
        REQUIRE(live.valid);
        CHECK(live.videoId == "jfKfPfyJRdk");

        const auto embed = yt2mp3::parseYouTubeUrl("https://www.youtube.com/embed/kJQP7kiw5Fk?start=30&autoplay=1");
        REQUIRE(embed.valid);
        CHECK(embed.videoId == "kJQP7kiw5Fk");
    }

    SECTION("Query parameter ordering and fragments")
    {
        const auto reordered = yt2mp3::parseYouTubeUrl(
            "https://www.youtube.com/watch?list=PL12345&v=M7lc1UVf-VE&index=2&t=120s#t=10");
        REQUIRE(reordered.valid);
        CHECK(reordered.videoId == "M7lc1UVf-VE");
        CHECK(reordered.canonicalUrl == "https://www.youtube.com/watch?v=M7lc1UVf-VE");
    }
}

TEST_CASE("UrlParser rejects empty and invalid URLs cleanly", "[UrlParser]")
{
    const std::array<std::string, 10> invalidInputs = {
        "",
        "   \t\n  ",
        "not a url",
        "https://vimeo.com/123456789",
        "https://notyoutube.com/watch?v=dQw4w9WgXcQ",
        "https://youtube.com.evil.example/watch?v=dQw4w9WgXcQ",
        "https://www.youtube.com/watch?v=tooShort",
        "https://www.youtube.com/watch?v=wayTooLong12345",
        "https://www.youtube.com/watch?v=invalid$chr",
        "https://www.youtube.com/channel/UC_x5XG1OV2P6uZZ5FSM9Ttw"
    };

    for (const auto& input : invalidInputs)
    {
        const auto parsed = yt2mp3::parseYouTubeUrl(input);
        INFO("Input: " << input);
        CHECK_FALSE(parsed.valid);
        CHECK(parsed.videoId.empty());
    }
}

TEST_CASE("UrlParser executes 1,000 parses in under 1 ms (0 ms per parse)", "[UrlParser][benchmark]")
{
    const std::array<std::string, 6> corpus = {
        "https://www.youtube.com/watch?v=dQw4w9WgXcQ&t=42s",
        "https://youtu.be/9bZkp7q19f0?si=tracking123",
        "https://music.youtube.com/watch?v=kJQP7kiw5Fk&list=RDAMVM",
        "https://www.youtube.com/shorts/jfKfPfyJRdk?feature=share",
        "https://www.youtube.com/live/M7lc1UVf-VE",
        "https://vimeo.com/123456789"
    };

    // Warm up any one-time initialization before timing hot path.
    std::size_t warmupCount = 0;
    for (const auto& url : corpus)
        warmupCount += yt2mp3::parseYouTubeUrl(url).videoId.size();
    REQUIRE(warmupCount > 0);

    constexpr int kIterations = 1000;
    std::size_t validCount = 0;

    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < kIterations; ++i)
    {
        const auto parsed = yt2mp3::parseYouTubeUrl(corpus[static_cast<std::size_t>(i) % corpus.size()]);
        if (parsed.valid)
            validCount += parsed.videoId.size();
    }
    const auto end = std::chrono::steady_clock::now();

    const double elapsedMs = std::chrono::duration<double, std::milli>(end - start).count();
    INFO("1,000 URL parses took " << elapsedMs << " ms");
    REQUIRE(validCount > 0);
    CHECK(elapsedMs < 1.0);
}
