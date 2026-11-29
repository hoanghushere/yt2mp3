# System Architecture — YT2MP3 VST (High-Performance Edition)

## 1. Triết lý tối ưu hiệu năng (Zero-Waste Pipeline)

Để đạt **tốc độ tải → phân tích → sẵn sàng kéo thả nhanh nhất có thể** và **tải CPU cực thấp trong Ableton Live**, YT2MP3 áp dụng kiến trúc **Single-Pass Streaming + Parallel DSP**:

1. **Parse `video_id` tức thì bằng C++ (0 ms):** Kiểm tra cache cục bộ ngay trước khi gọi bất kỳ tiến trình ngoài nào (Cache hit < 30 ms).
2. **Hiển thị tiêu đề tức thì qua YouTube oEmbed (~150 ms):** Gọi HTTP GET nhẹ song song để hiện tên bài hát trên UI ngay khi quá trình tải âm thanh mới bắt đầu.
3. **Single-Pass Pipe (`yt-dlp` → `ffmpeg` Dual-Output):** Chỉ khởi chạy `yt-dlp` **một lần duy nhất** (không gọi 2 lần `--dump-json` rồi mới tải), đẩy luồng audio trực tiếp qua pipe vào `ffmpeg` để **đồng thời**:
   - Ghi file `.mp3` đích với encoder nhanh (`libmp3lame -b:a 320k -compression_level 2`), VÀ
   - Xuất song song luồng PCM mono đã downsample (`22050 Hz, f32le`) vào RAM để tính **Waveform Peaks + BPM + Key** mà **không cần giải mã lại file MP3 từ ổ đĩa**.
4. **Phân tích song song đa nhân (Parallel DSP):** Chạy [MiniBPM](https://github.com/breakfastquay/minibpm), [libkeyfinder](https://github.com/mixxxdj/libkeyfinder) và bộ tính đỉnh sóng (`FloatVectorOperations::findMinAndMax`) đồng thời trên các nhân CPU riêng biệt.
5. **Tách biệt tuyệt đối 3 luồng (Audio / UI / Worker):** Đảm bảo `processBlock()` đạt mức tải `< 0.1%` DSP khi idle và UI giữ vững 60 FPS không giật lag.

```text
+-----------------------------------------------------------------------------+
|                            ABLETON LIVE (HOST)                              |
|  Audio Thread (<0.1% DSP) <-------------------------> Drag & Drop Target    |
+-------+-------------------------------------------------------+-------------+
        | (lock-free atomic audition)                           ^
        v                                                       | OS File Drag
+-------+-------------------+                           +-------+-------------+
|   YT2MP3AudioProcessor    |                           | YT2MP3PluginEditor  |
| - ScopedNoDenormals       | <--- callAsync(SafePtr) --| - Cached Waveform   |
| - Pre-allocated buffers   |                           |   Image (60 FPS)    |
| - Atomic gain & playhead  |                           | - oEmbed Title UI   |
+-------------+-------------+                           | - DragHandle        |
              |                                         +---------------------+
              | owns
              v
+-------------+---------------------------------------------------------------+
|                     PipelineController (Worker ThreadPool)                  |
|                                                                             |
|  URL -> C++ VideoID Regex -> [CacheManager O(1) RAM Map]                    |
|                                   |                                         |
|                        (hit <30ms)|               (miss)                    |
|                                   v                  |                      |
|                    Load .mp3 + .peaks                +--> [oEmbed HTTP]     |
|                                                      |    (Title in ~150ms) |
|                                                      v                      |
|                                       [Single-Pass Download & Transcode]    |
|                                       yt-dlp (-o -) | ffmpeg (Dual Output)  |
|                                          /                       \          |
|                                         v                         v         |
|                              [File: .tmp.mp3]           [RAM: 22kHz Mono]   |
|                                    |                      /      |      \   |
|                                    |                     v       v       v  |
|                                    |             [Waveform] [MiniBPM] [Key] |
|                                    |              (<5ms)    (Core A)(Core B)|
|                                    v                     \       |      /   |
|                        Atomic Rename -> Final MP3 <-------+------+-----+    |
|                        + Save .peaks (16KB) & index.json                    |
+-----------------------------------------------------------------------------+
```

## 2. Chi tiết tối ưu từng module

### 2.1. `UrlParser` & `CacheManager` (Cache Hit < 30 ms)
- **Zero-Process Cache Lookup:** Trích xuất `video_id` (11 ký tự) ngay trong C++ từ mọi định dạng URL (`youtube.com/watch?v=`, `youtu.be/`, `music.youtube.com/`, `youtube.com/shorts/`).
- **In-Memory Index:** Đọc `index.json` vào `std::unordered_map<std::string, TrackRecord>` một lần duy nhất lúc khởi tạo plugin.
- **Peak Cache (`.peaks`):** Lưu sẵn mảng đỉnh waveform (2048 cặp min/max `float`, dung lượng chỉ ~16 KB) cạnh file `.mp3` để lần mở lại vẽ sóng nhạc ngay lập tức mà không cần đọc hay giải mã lại file âm thanh.
- **Thư mục cache mặc định:**
  - **macOS:** `~/Music/YT2MP3/Cache/`
  - **Windows:** `%USERPROFILE%\Music\YT2MP3\Cache\`
- **Atomic Rename:** Ghi tạm `<video_id>.tmp.mp3`, sau khi có đủ tiêu đề + BPM + Key thì `rename()` nguyên tử sang `<SanitizedTitle>_<BPM>BPM_<Camelot>_<Key>.mp3`. Không tự ý xóa file cache để tránh mất tham chiếu clip trong Ableton Live trước khi người dùng chạy *Collect All and Save*.

### 2.2. `DownloadService` (Single-Pass Streaming)
- **Tránh Overhead PyInstaller:** Ưu tiên binary `yt-dlp` cài qua Homebrew / Python gốc thay vì bản one-file tự giải nén (giảm ~0.8–1.5 giây độ trễ khởi động mỗi lần bấm Fetch).
- **Lệnh Single-Pass Pipe:**
  1. `yt-dlp` tải luồng audio tốt nhất với tải phân đoạn song song (`--concurrent-fragments 4`), không ghi file trung gian ra đĩa:
     ```bash
     yt-dlp --no-playlist --no-part --no-mtime \
       --concurrent-fragments 4 \
       -f "bestaudio[ext=m4a]/bestaudio" \
       -o - "<URL>"
     ```
  2. `ffmpeg` nhận `stdin` từ `yt-dlp` và xuất **2 luồng cùng lúc** (1 lần decode duy nhất):
     ```bash
     ffmpeg -hide_banner -loglevel error -i pipe:0 \
       -map 0:a -c:a libmp3lame -b:a 320k -compression_level 2 "<cache>/<id>.tmp.mp3" \
       -map 0:a -ac 1 -ar 22050 -f f32le pipe:1
     ```
     - `-compression_level 2` trên `libmp3lame` cho tốc độ encode nhanh hơn 2–3 lần so với mức 0 trong khi chất lượng nghe thực tế ở 320 kbps gần như không đổi.
     - Luồng `pipe:1` (`22050 Hz`, mono, `float32`) có dung lượng nhỏ hơn **4 lần** so với stereo 44.1 kHz (~5 MB cho bài 3 phút), đủ gọn để giữ trực tiếp trong `std::vector<float>` trên RAM.
- **Parallel Metadata:** Song song với pipe trên, gửi 1 request HTTP GET tới YouTube oEmbed (`https://www.youtube.com/oembed?url=<URL>&format=json`) để lấy tiêu đề bài hát trong ~150 ms.
- **Cancel tức thì:** Khi người dùng bấm Cancel hoặc đóng plugin, gửi tín hiệu dừng và `kill()` cả hai tiến trình con ngay lập tức, dọn sạch file `.tmp.mp3`.

### 2.3. `AnalysisService` (Parallel Multi-Core DSP < 200 ms)
Ngay khi luồng `22050 Hz mono` trong RAM hoàn tất (không đọc lại từ ổ đĩa):
- **Phân tích song song 3 tác vụ cùng lúc:**
  1. **Waveform Peaks (< 5 ms):** Chia buffer thành 2048 bin, dùng SIMD `juce::FloatVectorOperations::findMinAndMax()` tính cặp `(min, max)` và lưu ra file `.peaks`.
  2. **BPM ([MiniBPM](https://github.com/breakfastquay/minibpm)):** Chạy trên Worker Core A với dải tempo mặc định `70–180 BPM`.
  3. **Key ([libkeyfinder](https://github.com/mixxxdj/libkeyfinder)):** Chạy trên Worker Core B (liên kết FFTW3 bật SIMD/NEON), ánh xạ qua bảng tra tĩnh `CamelotMapper` (`O(1)`) sang Standard + Camelot (ví dụ `Am / 8A`).
- **Smart Windowing cho track dài:** Với track dài trên 5 phút (ví dụ DJ set / nonstop 30–60 phút), chỉ trích **120 giây ở vùng giữa track** (bỏ intro/outro) đưa vào MiniBPM và libkeyfinder để giữ thời gian phân tích ổn định `< 200 ms`.

### 2.4. `WaveformView` & UI Rendering (60 FPS, < 1% CPU)
- **Cached Offscreen Image:** Vẽ toàn bộ sóng nhạc một lần duy nhất vào `juce::Image` (tái vẽ chỉ khi đổi track hoặc resize cửa sổ).
- **Lightweight Playhead Repaint:** Trong `timerCallback()` (60 Hz chỉ bật khi đang Play), chỉ gọi `repaint()` cho dải hẹp quanh vị trí playhead thay vì vẽ lại toàn bộ cửa sổ plugin.

### 2.5. Preview Playback (Real-Time Audio Thread Safe)
- Dùng `juce::ScopedNoDenormals` ở đầu `processBlock()`.
- Pre-allocate toàn bộ buffer tạm trong `prepareToPlay()`.
- Khi không bấm Play (`!isPlaying.load(std::memory_order_relaxed)`), `processBlock()` thoát ngay (pure pass-through, tốn `< 0.1%` CPU).
- Khi Play, đọc âm thanh qua `juce::BufferingAudioSource` (trên `TimeSliceThread` riêng, buffer đọc trước 32768 samples) + `juce::AudioTransportSource` và nhân với `previewGain` (`std::atomic<float>`).

### 2.6. Native Drag & Drop sang Ableton Live (Zero-Copy)
- Kế thừa `juce::DragAndDropContainer` ở `YT2MP3PluginEditor`.
- Vì file đích đã được đặt tên hoàn chỉnh sau bước phân tích, thao tác kéo từ `DragHandle` gọi ngay [`juce::DragAndDropContainer::performExternalDragDropOfFiles`](https://docs.juce.com/master/classjuce_1_1DragAndDropContainer.html) với `canMoveFiles = false` mà không tốn thời gian copy hay export lại.

## 3. Tối ưu biên dịch (Build & Compiler Flags)

- **C++20 + Release Optimization:** `-O3` (Clang/GCC) / `/O2` (MSVC) + bật **LTO** (`CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE`).
- **SIMD Architecture:** Hỗ trợ tối ưu Apple Silicon NEON (`arm64`) trên macOS và AVX2/SSE4.2 trên Windows x64.
- **Static Linking cho DSP:** Biên dịch tĩnh MiniBPM và libkeyfinder trực tiếp vào binary plugin để tránh chi phí load dynamic library khi Ableton quét plugin.

## 4. Cấu trúc thư mục mã nguồn

```text
yt2mp3/
├── CMakeLists.txt
├── README.md
├── PRD.md
├── ARCHITECTURE.md
├── ROADMAP.md
├── AGENTS.md
├── cmake/
│   └── Dependencies.cmake        # FetchContent cho JUCE, MiniBPM, libkeyfinder
├── src/
│   ├── PluginProcessor.h / .cpp  # AudioProcessor, lock-free audition, state
│   ├── PluginEditor.h / .cpp     # Main UI & DragAndDropContainer
│   ├── core/
│   │   ├── TrackRecord.h         # Data model (videoId, title, path, BPM, Key)
│   │   ├── UrlParser.h / .cpp    # Fast C++ regex trích xuất video_id (0 ms)
│   │   ├── PipelineController.h / .cpp  # Điều phối single-pass & parallel DSP
│   │   ├── BinaryLocator.h / .cpp       # Tìm yt-dlp & ffmpeg tối ưu theo OS
│   │   ├── DownloadService.h / .cpp     # Single-pass pipe yt-dlp -> ffmpeg
│   │   ├── AnalysisService.h / .cpp     # Parallel Peaks + MiniBPM + libkeyfinder
│   │   ├── CamelotMapper.h / .cpp       # O(1) lookup Standard + Camelot
│   │   └── CacheManager.h / .cpp        # RAM hash map + .peaks + index.json
│   └── ui/
│       ├── LookAndFeel.h / .cpp         # Dark theme phong cách Ableton
│       ├── UrlInputBar.h / .cpp         # Ô URL, Paste, Fetch, Cancel, Settings
│       ├── WaveformView.h / .cpp        # Offscreen Image + dirty-rect playhead
│       ├── MetadataBar.h / .cpp         # Badge BPM (÷2/×2), Key, nút Drag
│       ├── HistoryStrip.h / .cpp        # Danh sách track gần nhất trong cache
│       └── SettingsOverlay.h / .cpp     # Cấu hình cache dir & binary paths
└── tests/
    ├── UrlParserTests.cpp
    ├── CamelotMapperTests.cpp
    ├── FilenameSanitizerTests.cpp
    └── AnalysisServiceTests.cpp
```
