# Local FindFFTW3 shim so libkeyfinder's `find_package(FFTW3 REQUIRED)` resolves
# directly to our statically-built FetchContent FFTW3 target without needing
# a system-wide or Homebrew FFTW3 installation.

if(TARGET FFTW3::fftw3)
    set(FFTW3_FOUND TRUE)
    get_target_property(FFTW3_INCLUDE_DIRS fftw3 INTERFACE_INCLUDE_DIRECTORIES)
    set(FFTW3_INCLUDE_DIR "${FFTW3_INCLUDE_DIRS}")
    set(FFTW3_LIBRARIES FFTW3::fftw3)
    set(FFTW3_LIBRARY FFTW3::fftw3)
    return()
endif()
