include(Catch)

add_executable(yt2mp3_tests
    UrlParserTests.cpp
    CamelotMapperTests.cpp
    FilenameSanitizerTests.cpp
    AnalysisServiceTests.cpp
    CacheManagerTests.cpp
)

target_link_libraries(yt2mp3_tests
    PRIVATE
        yt2mp3_core
        Catch2::Catch2WithMain
)

yt2mp3_apply_compiler_options(yt2mp3_tests)

catch_discover_tests(yt2mp3_tests
    DISCOVERY_MODE PRE_TEST
)
