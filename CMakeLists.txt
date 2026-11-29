cmake_minimum_required(VERSION 3.22)

project(YT2MP3 VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Statically link the MSVC runtime (/MT in Release, /MTd in Debug) so Windows VST3/Standalone
# builds have zero dependency on an external VC++ Redistributable.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/Dependencies.cmake")

# Enable LTO in Release builds for YT2MP3 targets when supported by the toolchain
# (applied after Dependencies.cmake so 1,500+ third-party FFTW3/Catch2 units stay fast to build).
if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_CONFIGURATION_TYPES)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT YT2MP3_IPO_SUPPORTED OUTPUT YT2MP3_IPO_ERROR)
    if(YT2MP3_IPO_SUPPORTED)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        if(CMAKE_BUILD_TYPE STREQUAL "Release")
            set(CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE)
        endif()
    else()
        message(STATUS "YT2MP3: IPO/LTO not supported (${YT2MP3_IPO_ERROR}); continuing without LTO.")
    endif()
endif()

# Helper function applying project-wide C++20, warning, and Release flags
# strictly to YT2MP3 targets (leaving third-party dependency flags untouched).
function(yt2mp3_apply_compiler_options target_name)
    target_compile_features(${target_name} PUBLIC cxx_std_20)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE
            /W4
            /utf-8
            $<$<BOOL:${MSVC_IDE}>:/MP>
            /EHsc
            $<$<CONFIG:Release>:/O2>
            $<$<CONFIG:RelWithDebInfo>:/O2>
        )
    else()
        target_compile_options(${target_name} PRIVATE
            -Wall
            -Wextra
            $<$<CONFIG:Release>:-O3>
            $<$<CONFIG:RelWithDebInfo>:-O2>
        )
    endif()

    if(WIN32)
        target_compile_definitions(${target_name} PRIVATE
            NOMINMAX
            WIN32_LEAN_AND_MEAN=1
            _USE_MATH_DEFINES
        )
    endif()
endfunction()

# -----------------------------------------------------------------------------
# Headless Core Library (yt2mp3_core)
# Contains src/core/* ONLY; never links juce_gui_basics or src/ui/*.
# -----------------------------------------------------------------------------
file(GLOB YT2MP3_CORE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/*.cpp"
)
file(GLOB YT2MP3_CORE_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/*.h"
)

# Maintain a true STATIC target even during Milestone 1 before core .cpp files land.
if(NOT YT2MP3_CORE_SOURCES)
    set(_yt2mp3_core_anchor "${CMAKE_CURRENT_BINARY_DIR}/generated/yt2mp3_core_anchor.cpp")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
    if(NOT EXISTS "${_yt2mp3_core_anchor}")
        file(WRITE "${_yt2mp3_core_anchor}" "// Anchor translation unit for Milestone 1 static library yt2mp3_core.\nnamespace yt2mp3 { void yt2mp3CoreAnchor() noexcept {} }\n")
    endif()
    list(APPEND YT2MP3_CORE_SOURCES "${_yt2mp3_core_anchor}")
endif()

add_library(yt2mp3_core STATIC
    ${YT2MP3_CORE_SOURCES}
    ${YT2MP3_CORE_HEADERS}
)
target_include_directories(yt2mp3_core PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>"
)
target_link_libraries(yt2mp3_core PUBLIC
    juce::juce_core
    juce::juce_audio_basics
    minibpm
    keyfinder
    FFTW3::fftw3
)
yt2mp3_apply_compiler_options(yt2mp3_core)

# -----------------------------------------------------------------------------
# Plugin Target (YT2MP3: AU on macOS, VST3 / Standalone cross-platform)
# -----------------------------------------------------------------------------
set(_yt2mp3_formats VST3 Standalone)
set(_yt2mp3_can_copy_plugin FALSE)
if(APPLE)
    set(_yt2mp3_formats AU VST3 Standalone)
    set(_yt2mp3_au_dir "$ENV{HOME}/Library/Audio/Plug-Ins/Components")
    set(_yt2mp3_vst3_dir "$ENV{HOME}/Library/Audio/Plug-Ins/VST3")
    if(EXISTS "${_yt2mp3_au_dir}" OR EXISTS "${_yt2mp3_vst3_dir}")
        set(_yt2mp3_can_copy_plugin TRUE)
    endif()
endif()
option(YT2MP3_COPY_PLUGIN_AFTER_BUILD "Copy built plugin bundles to system plug-in directories" ${_yt2mp3_can_copy_plugin})

juce_add_plugin(YT2MP3
    COMPANY_NAME "YT2MP3"
    BUNDLE_ID "com.yt2mp3.plugin"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD ${YT2MP3_COPY_PLUGIN_AFTER_BUILD}
    PLUGIN_MANUFACTURER_CODE Ytmp
    PLUGIN_CODE Yt2m
    FORMATS ${_yt2mp3_formats}
    PRODUCT_NAME "YT2MP3"
    AU_MAIN_TYPE kAudioUnitType_Effect
    VST3_CATEGORIES "Fx|Tools"
    MICROPHONE_PERMISSION_ENABLED FALSE
    HARDENED_RUNTIME_ENABLED FALSE
)

file(GLOB YT2MP3_UI_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/*.h"
)

target_sources(YT2MP3 PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src/PluginProcessor.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/PluginProcessor.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/PluginEditor.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/PluginEditor.cpp"
    ${YT2MP3_UI_SOURCES}
)

target_include_directories(YT2MP3 PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_definitions(YT2MP3 PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_USE_MP3AUDIOFORMAT=1
)

target_link_libraries(YT2MP3
    PRIVATE
        yt2mp3_core
        juce::juce_audio_utils
        juce::juce_audio_formats
        $<$<CONFIG:Debug>:juce::juce_recommended_config_flags>
        juce::juce_recommended_lto_flags
    PUBLIC
        juce::juce_recommended_warning_flags
)
yt2mp3_apply_compiler_options(YT2MP3)

# -----------------------------------------------------------------------------
# Unit Tests & DSP Benchmarks (CTest / Catch2)
# -----------------------------------------------------------------------------
enable_testing()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
