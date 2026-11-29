# Product Requirements Document (PRD) — YT2MP3 VST

## 1. Bối cảnh & Vấn đề cần giải quyết

Khi sản xuất nhạc hoặc chuẩn bị sample/reference track trong **Ableton Live**, producer thường phải thực hiện nhiều bước rời rạc: mở trình duyệt → copy link → convert MP3 → dò tay BPM & Key → đổi tên file → kéo vào DAW.

**Mục tiêu của YT2MP3:** Rút gọn toàn bộ quy trình thành **một cửa sổ VST3/AU siêu nhẹ, tốc độ xử lý nhanh nhất có thể ngay trong Ableton Live**. Dán link → nhận sóng nhạc, BPM, Key trong vài giây → nghe thử tức thì → kéo thẳng vào project.

## 2. Đối tượng sử dụng & Môi trường mục tiêu

- **Người dùng:** Music producer, DJ, remixer làm việc trên **Ableton Live** (EDM, Vinahouse, Midtempo Bass, House, Hip-Hop).
- **Hệ điều hành:** macOS (Apple Silicon M1+ & Intel) và Windows 10/11 (x64).
- **Định dạng:** VST3 (macOS/Windows), AU (macOS), Standalone App.

## 3. Luồng người dùng chính (Core User Flow)

1. Mở plugin **YT2MP3** trên một Audio Track trong Ableton Live.
2. Dán link YouTube vào ô URL (hoặc bấm **Paste** để lấy từ clipboard).
3. Bấm **Fetch** (hoặc nhấn `Enter`):
   - **Nếu đã có trong cache:** Sóng nhạc, BPM, Key và nút kéo thả xuất hiện tức thì (`< 30 ms`).
   - **Nếu là link mới:** Tiêu đề bài hát hiển thị gần như ngay lập tức (~150 ms qua oEmbed) trong khi luồng tải + chuyển đổi MP3 + phân tích BPM/Key/Waveform chạy song song một lượt duy nhất.
4. Nghe thử trực tiếp qua kênh audio của Ableton (click tua trực tiếp trên waveform, chỉnh BPM `÷2` / `×2` nếu cần).
5. Nắm nút **DRAG TO ABLETON** và thả vào Arrangement View hoặc Session View.

## 4. Phạm vi tính năng

### 4.1. MVP (Phiên bản 1.0)

| Mã | Tính năng | Mô tả chi tiết |
| :--- | :--- | :--- |
| **F-01** | Nhập & parse URL tức thì | Ô nhập URL + nút `Paste`; trích xuất `video_id` bằng C++ trong 0 ms, hỗ trợ YouTube / YouTube Music / Shorts. |
| **F-02** | Single-Pass Download & MP3 | Chạy 1 lần [yt-dlp](https://github.com/yt-dlp/yt-dlp) (tải phân đoạn song song) pipe thẳng vào [FFmpeg](https://ffmpeg.org/download.html) xuất MP3 320 kbps (`compression_level 2`) + luồng PCM 22.05 kHz mono trong RAM. Hỗ trợ nút **Cancel** dừng sạch tiến trình tức thì. |
| **F-03** | Cache siêu tốc (MP3 + Peaks) | Tra cứu `video_id` trong RAM (`O(1)`), load ngay MP3 + file `.peaks` (16 KB) + metadata BPM/Key trong `< 30 ms`. |
| **F-04** | Waveform & Audition độ trễ thấp | Vẽ sóng nhạc từ mảng đỉnh SIMD lưu trên offscreen image (60 FPS, `< 1%` CPU), phát nghe thử qua Ableton với độ trễ click/tua `< 10 ms`. |
| **F-05** | Phân tích BPM song song | Chạy [MiniBPM](https://github.com/breakfastquay/minibpm) trên luồng PCM mono trong RAM (có smart windowing 120s cho track dài > 5 phút), kèm nút `÷2` / `×2`. |
| **F-06** | Phân tích Key song song | Chạy [libkeyfinder](https://github.com/mixxxdj/libkeyfinder) đồng thời trên nhân CPU riêng, hiển thị Standard (`Am`) + Camelot (`8A`). |
| **F-07** | Drag & Drop Zero-Copy | Kéo file MP3 trực tiếp sang Ableton Live qua [`juce::DragAndDropContainer::performExternalDragDropOfFiles`](https://docs.juce.com/master/classjuce_1_1DragAndDropContainer.html) không cần copy/export lại lúc kéo. |
| **F-08** | Đặt tên file tự động | Rename nguyên tử sau phân tích: `<Title>_<BPM>BPM_<Camelot>_<Key>.mp3` (ví dụ `Track_Name_140BPM_8A_Am.mp3`). |
| **F-09** | Lịch sử gần đây (History) | Thanh lịch sử 5–10 track gần nhất trong cache để bấm mở lại tức thì hoặc kéo thẳng vào Ableton. |
| **F-10** | Cài đặt cơ bản | Đổi thư mục cache, chỉ định đường dẫn `yt-dlp` / `ffmpeg` (ưu tiên binary native nhanh nhất), mở nhanh thư mục cache. |

### 4.2. Giai đoạn 2 (Post-MVP / Backlog)

- **Trim / Loop Region trước khi kéo:** Chọn đoạn In/Out trên waveform rồi cắt nhanh bằng FFmpeg stream-copy/fast-encode trước khi thả vào Ableton.
- **Tùy chọn xuất WAV 24-bit / MP3 320k:** Cho phép chọn nhanh định dạng đầu ra ngay trên thanh công cụ.
- **Sync Preview với Ableton Transport:** Tùy chọn nghe thử đồng bộ theo tempo DAW.
- **Browser Cookies tùy chọn:** Hỗ trợ `--cookies-from-browser` cho video giới hạn truy cập.

## 5. Yêu cầu UI / UX

- **Phong cách:** Dark theme tối giản tương đồng **Ableton Live 12** (`#1E1E1E` / `#262626`, chữ `#EAEAEA`, nhấn cam `#FF764D` / cyan `#38BDF8`).
- **Kích thước mặc định:** `640 × 360 px` (resize tối thiểu `560 × 320 px`).
- **Wireframe:**

```text
+-------------------------------------------------------------------+
| [YT2MP3]   [ https://youtube.com/watch?v=...  ] [Paste] [Fetch] ⚙ |
+-------------------------------------------------------------------+
| Track Title - Artist Name                                03:42    |
| [ BPM: 140.0  ÷2  ×2 ]   [ KEY: Am (8A) ]   [ ☰ DRAG TO ABLETON ] |
+-------------------------------------------------------------------+
|  || ||| ||||| |||| ||||||| |||| ||| ||||| |||| ||| |||| ||| |||   |
|  ------------------[PLAYHEAD]----------------------------------   |
+-------------------------------------------------------------------+
| [ ▶ Play ] [ ■ Stop ]  Gain: [====o--]   Status: Ready (24ms)     |
+-------------------------------------------------------------------+
| Recent: [Track A • 128 BPM • 6A] [Track B • 140 BPM • 8A]         |
+-------------------------------------------------------------------+
```

## 6. Ngân sách hiệu năng (Performance Budgets — Bắt buộc)

| Chỉ số | Mục tiêu (Target) |
| :--- | :--- |
| **Tải CPU trên Audio Thread (Idle)** | `< 0.1%` DSP load trong Ableton Live |
| **Tải CPU khi đang nghe thử (Audition)** | `< 1.0%` DSP load |
| **Cache Hit (Dán lại link cũ)** | `< 30 ms` đến khi hiện đầy đủ waveform + BPM + Key |
| **Hiển thị tiêu đề bài hát mới** | `< 300 ms` (qua oEmbed song song) |
| **Phân tích DSP (Waveform + BPM + Key)** | `< 250 ms` sau khi luồng PCM hoàn tất (kể cả track dài > 10 phút nhờ smart windowing) |
| **Khung hình giao diện (UI FPS)** | Ổn định `60 FPS` khi đang tải, phân tích hoặc chạy playhead |
| **RAM sử dụng (Idle / Active)** | `< 30 MB` idle / `< 80 MB` khi đang phân tích bài 5 phút |

## 7. Tiêu chí nghiệm thu (Acceptance Criteria — MVP)

1. Ableton Live quét và load được **VST3** & **AU** (macOS) / **VST3** (Windows), pass `auval` trên macOS, không gây spike CPU trên Audio Thread.
2. Dán link YouTube mới → tải, convert MP3 320 kbps và hiển thị xong Waveform + BPM + Key trong một lượt xử lý duy nhất (không spawn `yt-dlp` 2 lần, không decode lại MP3).
3. Bấm Play nghe thử phát ra tiếng tức thì qua Master track của Ableton, tua trên waveform không click/pop.
4. Kéo từ nút **DRAG TO ABLETON** thả vào Arrangement View & Session View → Ableton nhận clip hoàn chỉnh kèm tên chứa BPM và Key.
5. Dán lại link đã có trong cache → sẵn sàng kéo thả trong `< 30 ms`.
