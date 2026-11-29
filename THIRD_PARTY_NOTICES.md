# Third-Party Notices

YT2MP3 statically links or invokes the following third-party libraries and external tools. Version pins for C++ build dependencies are defined in [`cmake/Dependencies.cmake`](./cmake/Dependencies.cmake).

## Statically Linked C++ Libraries

### 1. JUCE (`9.0.6`)
- **Source:** https://github.com/juce-framework/JUCE
- **License:** Dual-licensed under GNU AGPLv3 or commercial JUCE 9 End User Licence Agreement.
- **Usage:** Audio plugin wrapper (VST3, AU, Standalone), GUI components, graphics, audio formats (`MP3AudioFormat` read support), and threading primitives.

### 2. MiniBPM (commit `43de9911eee6ebad20454732223dc141b73a9e6f`)
- **Source:** https://github.com/breakfastquay/minibpm
- **Copyright:** Copyright 2012–2025 Particular Programs Ltd.
- **License:** GNU General Public License v2 (GPLv2) or commercial licence.
- **Usage:** Offline tempo (BPM) estimation on in-memory mono PCM buffers.

### 3. libkeyfinder (`v2.2.6`)
- **Source:** https://github.com/mixxxdj/libkeyfinder
- **Copyright:** Copyright 2011–2015 Ibrahim Sha'ath & Mixxx contributors.
- **License:** GNU General Public License v3 (GPLv3) or later.
- **Usage:** Chromagram and musical key estimation.

### 4. FFTW3 (`3.3.10`)
- **Source:** https://fftw.org/ (tarball `fftw-3.3.10.tar.gz`)
- **Copyright:** Copyright Matteo Frigo and Massachusetts Institute of Technology.
- **License:** GNU General Public License v2 (GPLv2) or later (or commercial licence from MIT).
- **Usage:** Double-precision FFT backend statically linked for `libkeyfinder`.

## Test-Only Dependency (Not Distributed in Plugin Binaries)

### 5. Catch2 (`v3.8.1`)
- **Source:** https://github.com/catchorg/Catch2
- **License:** Boost Software License 1.0 (BSL-1.0).
- **Usage:** Unit tests and DSP/cache benchmarks in `tests/`.

## External Runtime Tools (Not Bundled)

YT2MP3 discovers and spawns user-installed `yt-dlp` and `ffmpeg` executables as separate child processes at runtime:

### 6. yt-dlp
- **Source:** https://github.com/yt-dlp/yt-dlp
- **License:** The Unlicense.

### 7. FFmpeg
- **Source:** https://ffmpeg.org/
- **License:** LGPLv2.1+ or GPLv2+ depending on user-installed distribution build options.
