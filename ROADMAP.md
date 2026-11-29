# Implementation Roadmap — YT2MP3 VST (High-Performance Edition)

Lộ trình gồm **5 Milestone**; mỗi Milestone kết thúc bằng bản build chạy thực tế và đo đạc hiệu năng trực tiếp trong **Ableton Live**.

## Milestone 1: High-Speed Scaffold & DAW Load Test
**Mục tiêu:** Dựng khung [JUCE](https://github.com/juce-framework/JUCE) + [CMake](https://github.com/juce-framework/JUCE/blob/master/docs/CMake%20API.md) với cờ tối ưu Release (`-O3`, LTO, SIMD), build **VST3 / AU / Standalone** và load vào Ableton Live.

- [ ] Tạo `CMakeLists.txt` và `cmake/Dependencies.cmake` (bật C++20, `-O3`, LTO, `COPY_PLUGIN_AFTER_BUILD TRUE`).
- [ ] Khởi tạo `YT2MP3AudioProcessor` với `ScopedNoDenormals` và pure pass-through (`< 0.1%` CPU).
- [ ] Khởi tạo `YT2MP3PluginEditor` dark theme (`640×360`).
- [ ] Kiểm thử load VST3/AU trong Ableton Live và chạy `auval` trên macOS.

**Definition of Done (DoD):**
- Build Release sạch (0 error), Ableton nhận plugin và DSP meter hiển thị `< 0.1%` khi idle.

---

## Milestone 2: Instant URL Cache & Single-Pass Pipe Pipeline
**Mục tiêu:** Tải & chuyển đổi YouTube → MP3 320 kbps trong **1 lượt pipe duy nhất**, đồng thời lấy luồng PCM `22050 Hz mono` trong RAM và hiển thị tiêu đề tức thì.

- [ ] Xây dựng `UrlParser` (C++ regex trích xuất `video_id` trong 0 ms) + unit test.
- [ ] Xây dựng `CacheManager` với `unordered_map` trong RAM, lưu `index.json` và quản lý thư mục cache.
- [ ] Xây dựng `BinaryLocator` ưu tiên binary native (`yt-dlp`, `ffmpeg`) tránh overhead tự giải nén.
- [ ] Xây dựng `DownloadService`:
  - Gọi song song YouTube oEmbed lấy tiêu đề (~150 ms).
  - Chạy single-pass pipe `yt-dlp --concurrent-fragments 4 -o - | ffmpeg` xuất đồng thời `.tmp.mp3` (`compression_level 2`) và `f32le 22050 Hz mono` qua `pipe:1`.
  - Hỗ trợ Cancel dừng sạch cả 2 tiến trình con ngay lập tức.

**Definition of Done (DoD):**
- Dán link mới → tiêu đề hiện `< 300 ms`, tải xong `.mp3` kèm buffer PCM trong RAM mà không gọi `yt-dlp` lần 2 hay đọc lại MP3 từ đĩa.
- Hủy giữa chừng không để lại zombie process hoặc file `.tmp.mp3` rác.

---

## Milestone 3: Parallel Multi-Core DSP (Peaks + BPM + Key)
**Mục tiêu:** Tính đồng thời **Waveform Peaks, BPM và Key** từ buffer PCM trong RAM dưới `< 250 ms` và lưu cache `.peaks`.

- [ ] Tích hợp [MiniBPM](https://github.com/breakfastquay/minibpm) và [libkeyfinder](https://github.com/mixxxdj/libkeyfinder) (build tĩnh + tối ưu SIMD/FFTW3).
- [ ] Xây dựng `AnalysisService` chạy song song 3 tác vụ trên `ThreadPool`:
  - Tính 2048 cặp đỉnh waveform bằng `juce::FloatVectorOperations::findMinAndMax()` (`< 5 ms`), lưu file `.peaks` (16 KB).
  - Chạy `MiniBPM` và `libkeyfinder` song song (áp dụng smart windowing 120s cho track > 5 phút).
- [ ] Xây dựng `CamelotMapper` (`O(1)`) + `FilenameSanitizer` + atomic rename sang `<Title>_<BPM>BPM_<Camelot>_<Key>.mp3`.
- [ ] Viết unit test kiểm tra 24 tông nhạc, sanitize tên file và benchmark thời gian phân tích `< 250 ms`.

**Definition of Done (DoD):**
- Phân tích xong Waveform + BPM + Key trong `< 250 ms` sau khi có PCM.
- Bấm `÷2` / `×2` cập nhật tức thì BPM hiển thị và đổi tên file đích.

---

## Milestone 4: 60 FPS Cached Waveform & Low-Latency Audition
**Mục tiêu:** Hiển thị sóng nhạc mượt 60 FPS tốn `< 1%` CPU và nghe thử tức thì qua kênh audio của Ableton.

- [ ] Xây dựng `WaveformView` vẽ từ mảng `.peaks` lên offscreen `juce::Image`, chỉ `repaint()` vùng hẹp quanh playhead khi phát nhạc.
- [ ] Tích hợp `juce::BufferingAudioSource` (read-ahead trên `TimeSliceThread`) + `juce::AudioTransportSource` + atomic gain vào `YT2MP3AudioProcessor`.
- [ ] Hỗ trợ Play/Stop và click tua trực tiếp trên waveform với độ trễ `< 10 ms`.

**Definition of Done (DoD):**
- Dán link đã có trong cache → vẽ xong sóng nhạc + BPM + Key trong `< 30 ms`.
- Nghe thử mượt, không glitch/click khi tua hoặc khi đóng mở cửa sổ plugin trong Ableton.

---

## Milestone 5: Zero-Copy Drag & Drop, History & Profiling
**Mục tiêu:** Hoàn thiện kéo thả siêu nhanh sang Ableton Live, thanh lịch sử, cài đặt và đo đạc benchmark thực tế.

- [ ] Triển khai [`performExternalDragDropOfFiles`](https://docs.juce.com/master/classjuce_1_1DragAndDropContainer.html) (`canMoveFiles = false`) trên `DragHandle` và vùng kéo của `WaveformView`.
- [ ] Xây dựng `HistoryStrip` (5–10 track gần nhất, bấm mở lại `< 30 ms` hoặc kéo thẳng từ lịch sử).
- [ ] Xây dựng `SettingsOverlay` (chọn thư mục cache, binary path, mở Finder/Explorer).
- [ ] Profiling thực tế trên macOS (Instruments / Ableton CPU Meter) và Windows để xác nhận đạt toàn bộ Performance Budgets trong [PRD.md](./PRD.md).

**Definition of Done (DoD):**
- Kéo thả mượt 100% vào Arrangement View & Session View của Ableton Live.
- Đạt đủ toàn bộ ngân sách hiệu năng và tiêu chí nghiệm thu trong [PRD.md](./PRD.md).
