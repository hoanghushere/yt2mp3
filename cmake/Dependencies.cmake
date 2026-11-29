include(FetchContent)

# CMake 4.x requires policy version >= 3.5 for older third-party CMakeLists (e.g. FFTW3 3.3.10, libkeyfinder v2.2.6).
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
set(CMAKE_POLICY_DEFAULT_CMP0069 NEW)
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)

# Keep third-party libraries static and skip their internal test binaries.
set(_yt2mp3_saved_build_shared "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build static third-party dependencies" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "Disable FFTW3 test binaries" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "Disable third-party CTest suites" FORCE)

# -----------------------------------------------------------------------------
# 1. JUCE (9.0.6)
# -----------------------------------------------------------------------------
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 9.0.6
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(JUCE)

# -----------------------------------------------------------------------------
# 2. MiniBPM (commit 43de9911eee6ebad20454732223dc141b73a9e6f)
#    Upstream has no CMakeLists.txt, so we define the static library target.
# -----------------------------------------------------------------------------
FetchContent_Declare(
    minibpm
    GIT_REPOSITORY https://github.com/breakfastquay/minibpm.git
    GIT_TAG 43de9911eee6ebad20454732223dc141b73a9e6f
)
FetchContent_MakeAvailable(minibpm)

if(NOT TARGET minibpm)
    add_library(minibpm STATIC
        "${minibpm_SOURCE_DIR}/src/MiniBpm.cpp"
        "${minibpm_SOURCE_DIR}/src/MiniBpm.h"
    )
    target_include_directories(minibpm PUBLIC
        "$<BUILD_INTERFACE:${minibpm_SOURCE_DIR}/src>"
    )
    target_compile_features(minibpm PUBLIC cxx_std_11)
    set_target_properties(minibpm PROPERTIES
        POSITION_INDEPENDENT_CODE ON
    )
endif()

# -----------------------------------------------------------------------------
# 3. FFTW3 (3.3.10 release tarball with pre-generated codelets, double precision)
# -----------------------------------------------------------------------------
set(ENABLE_FLOAT OFF CACHE BOOL "Use double precision for libkeyfinder" FORCE)
set(ENABLE_LONG_DOUBLE OFF CACHE BOOL "" FORCE)
set(ENABLE_QUAD_PRECISION OFF CACHE BOOL "" FORCE)
set(ENABLE_THREADS OFF CACHE BOOL "" FORCE)
set(ENABLE_OPENMP OFF CACHE BOOL "" FORCE)
set(DISABLE_FORTRAN ON CACHE BOOL "" FORCE)

if(NOT MSVC)
    if((APPLE AND CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64")
       OR (NOT APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
       OR (APPLE AND NOT CMAKE_OSX_ARCHITECTURES AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$"))
        set(ENABLE_SSE2 ON CACHE BOOL "" FORCE)
    endif()
endif()

FetchContent_Declare(
    fftw3
    URL https://fftw.org/fftw-3.3.10.tar.gz
    URL_HASH SHA256=56c932549852cddcfafdab3820b0200c7742675be92179e59e6215b340e26467
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(fftw3)

target_include_directories(fftw3 PUBLIC
    "$<BUILD_INTERFACE:${fftw3_SOURCE_DIR}/api>"
)
set_target_properties(fftw3 PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)
if(NOT TARGET FFTW3::fftw3)
    add_library(FFTW3::fftw3 ALIAS fftw3)
endif()

# -----------------------------------------------------------------------------
# 4. libkeyfinder (v2.2.6, static library wired to FFTW3::fftw3)
# -----------------------------------------------------------------------------
list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}")

FetchContent_Declare(
    keyfinder
    GIT_REPOSITORY https://github.com/mixxxdj/libkeyfinder.git
    GIT_TAG v2.2.6
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(keyfinder)

set_target_properties(keyfinder PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)

# Expose headers under both <src/keyfinder.h> (upstream build interface) and
# <keyfinder/keyfinder.h> (matching installed layout).
set(_keyfinder_include_root "${CMAKE_BINARY_DIR}/_deps/keyfinder-include")
file(GLOB _keyfinder_headers "${keyfinder_SOURCE_DIR}/src/*.h")
file(COPY ${_keyfinder_headers} DESTINATION "${_keyfinder_include_root}/keyfinder")
target_include_directories(keyfinder PUBLIC
    "$<BUILD_INTERFACE:${_keyfinder_include_root}>"
)

# -----------------------------------------------------------------------------
# 5. Catch2 (v3.8.1) for unit tests & DSP benchmarks
# -----------------------------------------------------------------------------
FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.8.1
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(Catch2)
list(APPEND CMAKE_MODULE_PATH "${Catch2_SOURCE_DIR}/extras")

if(DEFINED _yt2mp3_saved_build_shared AND NOT _yt2mp3_saved_build_shared STREQUAL "")
    set(BUILD_SHARED_LIBS "${_yt2mp3_saved_build_shared}" CACHE BOOL "" FORCE)
else()
    unset(BUILD_SHARED_LIBS CACHE)
endif()
