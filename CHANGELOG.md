# Changelog

All notable changes to **YT2MP3** are documented in this file.

## [1.0.0] - 2026-11-30

### Added
- **Single-Pass Download & Transcoding Pipeline:**
  - Instant C++ `UrlParser` extracting 11-character `video_id` from `youtube.com/watch?v=`, `youtu.be/`, `music.youtube.com/`, `shorts/`, `live/`, and `embed/` URLs without spawning external processes.
  - Parallel YouTube oEmbed metadata fetch alongside a single OS pipe from `yt-dlp` (`--concurrent-fragments 4 -o -`) into `ffmpeg` dual-output (320 kbps `.tmp.mp3` + in-memory `22050 Hz` mono `f32le` PCM).
  - Cross-platform process cleanup (`SIGKILL` + `waitpid` on POSIX; Windows Job Object `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE` + `TerminateJobObject` on Windows) ensuring immediate cancellation and `.tmp.mp3` cleanup.
- **Parallel Multi-Core DSP Analysis:**
  - SIMD waveform peak extraction (`juce::FloatVectorOperations::findMinAndMax`) into 2048-bin `16,384`-byte `.peaks` files.
  - Concurrent tempo estimation via **MiniBPM** (`70–180 BPM` range) and musical key detection via **libkeyfinder** + statically linked **FFTW3**, mapped bijectively via `CamelotMapper` (`1A–12A`, `1B–12B`).
  - Centered 120-second smart windowing for tracks longer than 5 minutes (`> 300s`).
- **Cache, History & Atomic Filename Formatting:**
  - `CacheManager` O(1) RAM lookup backed by `index.json`, UTF-8 path handling (`PathUtils`), collision-safe atomic commits/renames (`<Title>_<BPM>BPM_<Camelot>_<Key>.mp3`), `÷2` / `×2` BPM filename updates, and up to 10 recent tracks.
  - Windows safe file-handle release before MP3 rename (`PreFileMutationCallback`) preserving playback position and resume state.
- **Real-Time Audio & Ableton Live 12 Dark UI:**
  - Lock-free, zero-allocation `YT2MP3AudioProcessor` (`juce::ScopedNoDenormals`, 3-slot `AbstractFifo` audition ring buffer fed by `TimeSliceThread`).
  - Offscreen-cached `WaveformView` with 60 Hz dirty-rect playhead repaint, `MetadataBar`, `HistoryStrip`, `SettingsOverlay`, and zero-copy external drag-and-drop (`performExternalDragDropOfFiles(..., false)`).
- **Packaging, CI & Release Automation:**
  - macOS Universal/native `.pkg` (`pkgbuild`/`productbuild`) and `.dmg` (`hdiutil`) packager (`packaging/macos/package_macos.sh`).
  - Windows x64 Inno Setup installer (`YT2MP3.iss`), portable `.zip` packager (`package_windows.ps1`), and native VST3 export verification (`verify_vst3.ps1`).
  - GitHub Actions CI (`.github/workflows/ci.yml`) and multi-platform GitHub Release workflow (`.github/workflows/release.yml`).
