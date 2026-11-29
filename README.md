# YT2MP3 — High-Performance YouTube to Ableton VST3 / AU Plugin

Plugin **VST3 / AU** hiệu năng cao chạy trực tiếp trong **Ableton Live** (macOS Apple Silicon/Intel & Windows x64): dán link YouTube → tải & chuyển đổi MP3 **một lượt duy nhất (Single-Pass Pipe)** → tính song song **Waveform, BPM & Key (Standard + Camelot)** trong RAM → nghe thử tức thì và **kéo thả Zero-Copy** thẳng vào project.

## Điểm mạnh về tốc độ & hiệu năng

- **Cache Hit < 30 ms:** Parse `video_id` ngay bằng C++ (0 ms), tra cứu `unordered_map` trong RAM và dựng sóng nhạc tức thì từ file `.peaks` (16 KB) mà không giải mã lại MP3.
- **Single-Pass Pipe (Không gọi `yt-dlp` 2 lần, không decode lại MP3):** Chạy 1 lần [yt-dlp](https://github.com/yt-dlp/yt-dlp) (`--concurrent-fragments 4`) đẩy thẳng sang [FFmpeg](https://ffmpeg.org/download.html) xuất **đồng thời** file MP3 320 kbps (`libmp3lame -compression_level 2`) và luồng PCM `22050 Hz mono` vào RAM, kết hợp gọi YouTube oEmbed song song để hiện tiêu đề bài hát trong ~150 ms.
- **Parallel Multi-Core DSP (< 250 ms):** Tính đồng thời đỉnh waveform bằng SIMD (`FloatVectorOperations`), BPM bằng [MiniBPM](https://github.com/breakfastquay/minibpm) và Key (Standard + Camelot) bằng [libkeyfinder](https://github.com/mixxxdj/libkeyfinder) trên các nhân CPU riêng (có smart windowing 120s cho track dài).
- **Siêu nhẹ trong Ableton Live:** Audio thread lock-free & zero-allocation (`< 0.1%` DSP load khi idle), waveform cache vào offscreen image (60 FPS, `< 1%` CPU), kéo thả trực tiếp qua [`juce::DragAndDropContainer::performExternalDragDropOfFiles`](https://docs.juce.com/master/classjuce_1_1DragAndDropContainer.html).

## Tài liệu dự án

| File | Nội dung |
| :--- | :--- |
| [PRD.md](./PRD.md) | Yêu cầu sản phẩm, ngân sách hiệu năng (Performance Budgets), wireframe UI và tiêu chí nghiệm thu |
| [ARCHITECTURE.md](./ARCHITECTURE.md) | Kiến trúc Single-Pass Pipe, Parallel Multi-Core DSP, tối ưu compiler và cấu trúc mã nguồn |
| [ROADMAP.md](./ROADMAP.md) | Lộ trình 5 Milestone kèm benchmark và Definition of Done |
| [AGENTS.md](./AGENTS.md) | Quy chuẩn C++20/JUCE, luật real-time audio thread P0 và quy trình kiểm thử |
| [CHANGELOG.md](./CHANGELOG.md) | Lịch sử phiên bản và thay đổi phát hành |
| [THIRD_PARTY_NOTICES.md](./THIRD_PARTY_NOTICES.md) | Giấy phép và ghi nhận các thư viện mã nguồn mở đi kèm |

## Tech Stack

- **Framework:** [JUCE](https://github.com/juce-framework/JUCE) 9.0.6 (C++20, `-O3` / `/O2`, LTO, SIMD) quản lý bằng [JUCE CMake API](https://github.com/juce-framework/JUCE/blob/master/docs/CMake%20API.md).
- **Định dạng Plugin:** VST3 (macOS & Windows), AU (macOS), Standalone App.
- **Download & Transcode:** [yt-dlp](https://github.com/yt-dlp/yt-dlp) (ưu tiên bản Homebrew/Python native để tránh độ trễ giải nén PyInstaller) + [FFmpeg](https://ffmpeg.org/download.html).
- **Audio Analysis (Offline C++):** [MiniBPM](https://github.com/breakfastquay/minibpm) (BPM) và [libkeyfinder](https://github.com/mixxxdj/libkeyfinder) + [FFTW3](https://fftw.org/) (Key + Camelot, static-linked).

---

## Cài đặt cho người dùng (macOS & Windows)

### 1. macOS (Apple Silicon & Intel Universal)

Tải về **`YT2MP3-<version>-macOS-Universal.dmg`** hoặc **`.pkg`** từ trang [GitHub Releases](../../releases):

- **Cách khuyến nghị (`.pkg`):** Mở `YT2MP3 Installer.pkg` để tự động cài cả 3 thành phần:
  - VST3: `/Library/Audio/Plug-Ins/VST3/YT2MP3.vst3`
  - AU: `/Library/Audio/Plug-Ins/Components/YT2MP3.component`
  - Standalone: `/Applications/YT2MP3.app`
- **Cài `yt-dlp` và `ffmpeg` (bắt buộc để tải link YouTube):**
  ```bash
  brew install yt-dlp ffmpeg
  ```
- **Nếu macOS Gatekeeper chặn bản build chưa notarized:**
  ```bash
  xattr -dr com.apple.quarantine \
    "/Library/Audio/Plug-Ins/VST3/YT2MP3.vst3" \
    "/Library/Audio/Plug-Ins/Components/YT2MP3.component" \
    "/Applications/YT2MP3.app"
  ```

### 2. Windows (x64)

Tải về từ trang [GitHub Releases](../../releases):

- **Trình cài đặt (`YT2MP3-<version>-Windows-x64-Setup.exe`):** Chạy với quyền Administrator để cài:
  - VST3 (64-bit): `C:\Program Files\Common Files\VST3\YT2MP3.vst3`
  - Standalone (tùy chọn): `C:\Program Files\YT2MP3\YT2MP3.exe`
- **Bản Portable (`YT2MP3-<version>-Windows-x64-Portable.zip`):** Giải nén và copy thư mục `YT2MP3.vst3` vào `C:\Program Files\Common Files\VST3\`.
- **Cài `yt-dlp` và `ffmpeg`:**
  ```powershell
  winget install yt-dlp.yt-dlp Gyan.FFmpeg
  ```
  *(Hoặc trỏ trực tiếp tới `yt-dlp.exe` và `ffmpeg.exe` trong giao diện `⚙ Settings` của plugin.)*

Sau khi cài đặt, mở **Ableton Live → Settings → Plug-Ins** và bật quét **VST3** (và **Audio Units** trên macOS).

---

## Build từ mã nguồn & Đóng gói phát hành

### macOS (Apple Silicon / Intel)

```bash
brew install cmake yt-dlp ffmpeg
mkdir -p ~/Library/Audio/Plug-Ins/Components ~/Library/Audio/Plug-Ins/VST3

cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build --output-on-failure
auval -v aufx Yt2m Ytmp
```

Đóng gói `.pkg` & `.dmg` cục bộ:
```bash
./packaging/macos/package_macos.sh --build-dir build --out-dir dist
```

### Windows (x64, Visual Studio 2022)

Yêu cầu Visual Studio 2022 (Desktop development with C++), CMake `>= 3.22`, và [Inno Setup 6](https://jrsoftware.org/isinfo.php) (để đóng gói `-Setup.exe`):

```powershell
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure

# Kiểm tra export VST3 (InitDll / GetPluginFactory / ExitDll)
pwsh -File packaging/windows/verify_vst3.ps1 -BuildDir build

# Đóng gói Setup.exe & Portable.zip
pwsh -File packaging/windows/package_windows.ps1 -BuildDir build -OutDir dist
```

### Phát hành GitHub Release tự động

Repository đã cấu hình sẵn 2 workflow trong [`.github/workflows/`](./.github/workflows):
- [`ci.yml`](./.github/workflows/ci.yml): Chạy build Release + `ctest` + `auval` (macOS) + `verify_vst3.ps1` (Windows) + kiểm tra đóng gói cho mọi commit/PR.
- [`release.yml`](./.github/workflows/release.yml): Khi push tag dạng `v*` (ví dụ `git tag v1.0.0 && git push origin v1.0.0`) hoặc chạy `workflow_dispatch`, tự động build **macOS Universal (`arm64` + `x86_64`)** và **Windows `x64`**, chạy toàn bộ kiểm thử, tạo `.dmg`, `.pkg`, `-Windows-x64-Setup.exe`, `-Windows-x64-Portable.zip`, `SHA256SUMS.txt` và publish GitHub Release.
