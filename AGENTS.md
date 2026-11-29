# AGENTS.md — Hướng dẫn cho AI Coding Agents

Tài liệu này quy định các nguyên tắc bắt buộc khi AI coding agents phát triển, tối ưu hoặc review mã nguồn trong dự án **YT2MP3**.

## 1. Tài liệu nguồn sự thật (Source of Truth)
Luôn đọc trước khi thay đổi mã nguồn:
- [PRD.md](./PRD.md) — Yêu cầu sản phẩm, ngân sách hiệu năng và tiêu chí nghiệm thu.
- [ARCHITECTURE.md](./ARCHITECTURE.md) — Kiến trúc Single-Pass Pipe, Parallel DSP và cấu trúc thư mục.
- [ROADMAP.md](./ROADMAP.md) — Thứ tự Milestone và Definition of Done.

## 2. Quy tắc bất di bất dịch về Hiệu năng & Real-Time Audio

Vi phạm bất kỳ quy tắc nào dưới đây là lỗi **P0 (Critical)**:

1. **Audio Thread (`processBlock`) tuyệt đối lock-free & zero-allocation:**
   - Luôn có `juce::ScopedNoDenormals` ở đầu `processBlock()`.
   - Cấm `new`, `malloc`, `std::vector::push_back`, tạo `juce::String`, khóa `std::mutex`/`CriticalSection`, hoặc gọi I/O / `ChildProcess`.
   - Mọi buffer tạm phải được cấp phát trước trong `prepareToPlay()`.
   - Khi không nghe thử, short-circuit ngay bằng `std::atomic<bool>::load(std::memory_order_relaxed)` để giữ tải DSP `< 0.1%`.
2. **Không bao giờ phá vỡ Single-Pass Pipeline:**
   - Cấm gọi `yt-dlp` 2 lần cho cùng một URL (không chạy `--dump-json` nối tiếp với lệnh download).
   - Cấm giải mã lại file `.mp3` từ ổ đĩa để tính Waveform/BPM/Key khi đã có luồng PCM `22050 Hz mono` từ pipe của `ffmpeg`.
   - Cấm chặn UI/Message Thread để chờ mạng, đĩa hay DSP. Mọi callback về UI phải dùng `juce::MessageManager::callAsync` với `juce::Component::SafePointer`.
3. **Dọn dẹp tiến trình con & tài nguyên tuyệt đối sạch:**
   - Khi Cancel hoặc hủy plugin (`~YT2MP3AudioProcessor`), bắt buộc dừng `ThreadPool`, `kill()` toàn bộ tiến trình `yt-dlp` / `ffmpeg` đang chạy và xóa file `.tmp.mp3` dang dở.
4. **Tối ưu UI Rendering:**
   - Vẽ waveform lên offscreen `juce::Image` cache; không duyệt lại hàng nghìn điểm mẫu trong mỗi frame `paint()` của playhead.
   - Chỉ bật timer 60 Hz khi đang phát nghe thử; tắt timer khi dừng để CPU idle về `0%`.
5. **Drag & Drop Zero-Copy an toàn:**
   - Luôn gọi [`juce::DragAndDropContainer::performExternalDragDropOfFiles`](https://docs.juce.com/master/classjuce_1_1DragAndDropContainer.html) với `canMoveFiles = false`.
   - Chỉ kích hoạt kéo thả khi file đích đã được `rename()` hoàn chỉnh.

## 3. Quy chuẩn mã nguồn & Build

- **Chuẩn ngôn ngữ:** C++20, bật cảnh báo nghiêm ngặt (`-Wall -Wextra` trên Clang/GCC, `/W4` trên MSVC) cho `src/`.
- **Cờ tối ưu Release:** Bắt buộc bật `-O3` / `/O2` và LTO (`CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE`) cho build Release.
- **Quản lý dependency:** Pin phiên bản/commit cố định trong `cmake/Dependencies.cmake`; tách sạch `src/core/` khỏi `src/ui/` để chạy unit test và benchmark độc lập không cần GUI.

## 4. Quy trình xác minh & Audit

Trước khi báo hoàn thành mỗi Milestone hoặc PR:
1. **Build Release sạch:**
   ```bash
   cmake --build build --config Release
   ```
2. **Chạy toàn bộ unit tests & benchmark DSP:**
   ```bash
   ctest --test-dir build --output-on-failure
   ```
3. **Kiểm tra Audio Unit validation trên macOS:**
   ```bash
   auval -v aumu <SUBTYPE> <MANUF>
   ```
4. **Phân loại lỗi khi review code:**
   - **P0:** Crash, use-after-free, vi phạm real-time audio thread, zombie process, lỗi build, hoặc hồi quy hiệu năng (double-decode / spawn `yt-dlp` 2 lần).
   - **P1:** Sai BPM/Key, lỗi Drag & Drop vào Ableton, hỏng cache `.peaks`/`index.json`, sai tên file.
   - **P2:** Cải thiện UI/UX nhỏ, refactor cấu trúc.
