# CLAUDE.md – PAAPI Smart Irrigation

Hướng dẫn cho Claude Code. Đọc toàn bộ file này và spec của milestone đang làm trước khi viết code.

## 1. Dự án

Hệ thống tưới IoT trên **ESP32 DevKit V1** (1 cảm biến độ ẩm đất điện dung + 1 relay bơm) dùng
thuật toán **PAAPI – Plant-Aware Adaptive Predictive Irrigation**: quyết định tưới theo hồ sơ từng
loài cây, giai đoạn sinh trưởng, môi trường (VPD, ánh sáng), dự báo độ ẩm, FAO-56 ETc, thời tiết
và tự học đặc tính của từng chậu. PAAPI là tên đề xuất của dự án, không phải thuật toán đã công bố.

- Thiết kế gốc (ý tưởng, lý do): `docs/DESIGN.md`
- Đặc tả để triển khai: `docs/specs/` — **spec là nguồn sự thật**; nếu DESIGN.md và spec mâu thuẫn, theo spec.

## 2. Công nghệ bắt buộc

| Phần | Công nghệ |
|------|-----------|
| Ngôn ngữ firmware | **C99** (không dùng C++) |
| Framework | **ESP-IDF v5.1+** (không dùng Arduino) |
| Build | PlatformIO `framework = espidf`, đồng thời build được bằng `idf.py` |
| Unit test lõi | `gcc` trên máy tính qua `Makefile` (không cần ESP32) |

## 3. Cấu trúc thư mục cần tạo

```
firmware/
  CMakeLists.txt              project ESP-IDF
  platformio.ini              env esp32dev, framework espidf, src_dir = main
  sdkconfig.defaults
  Makefile                    `make test` – build & chạy test lõi bằng gcc
  main/                       lớp phần cứng (spec 02)
    CMakeLists.txt
    main.c
    board_config.h
  components/paapi/           lõi thuật toán (spec 01) – C thuần, không phụ thuộc ESP-IDF
    CMakeLists.txt
    include/  paapi.h paapi_types.h plant_profiles.h moisture_math.h
              moisture_predictor.h irrigation_decision.h irrigation_controller.h
    src/      *.c tương ứng
  test/
    test_paapi.c              unit test + mô phỏng chậu cây
docs/
  DESIGN.md
  specs/01-core-irrigation.md
  specs/02-firmware-espidf.md
```

## 4. Quy tắc code (bắt buộc)

1. **`components/paapi/` không được include bất kỳ header nào của ESP-IDF/FreeRTOS**, không gọi
   `esp_timer_get_time()`, `printf` để log, hay malloc. Chỉ dùng `<stdint.h> <stdbool.h> <math.h> <string.h> <stddef.h>`.
2. **Thời gian luôn được truyền vào** dưới dạng `uint32_t now_ms`. So sánh thời gian chỉ bằng phép trừ
   không dấu `(uint32_t)(now - t) >= x` để chịu tràn (~49 ngày). Không so sánh trực tiếp `now > t`.
3. **Đơn vị cố định:** độ ẩm `%` (0–100), thời gian `ms`, VPD `kPa`, ET `mm/ngày`. Tên biến có hậu tố đơn vị
   (`_ms`, `_pct`, `_kpa`, `_mm`).
4. **Tiền tố:** mọi hàm/kiểu public bắt đầu bằng `paapi_`, kiểu kết thúc `_t`, enum hằng `PAAPI_...`.
   Hàm nội bộ là `static`.
5. Không cấp phát động. Struct cấu hình chỉ chứa kiểu kích thước cố định (mảng `char`, không con trỏ)
   để lưu thẳng vào NVS bằng `nvs_set_blob`.
6. Mỗi header có include guard và khối `extern "C"`.
7. Hàm nhận con trỏ `const` cho đầu vào chỉ đọc; trả struct nhỏ theo giá trị được phép.
8. Build test với `-std=c99 -Wall -Wextra -Werror -pedantic`. **Chạy `make test` sau mọi thay đổi ở `components/paapi`**
   và chỉ coi task hoàn thành khi 100% test qua.
9. Mỗi thay đổi hành vi phải có test mới. Không sửa expected value trong test để "cho qua" — nếu spec sai, dừng lại và báo.
10. Comment & tài liệu bằng tiếng Việt, định danh tiếng Anh.
11. An toàn bơm có 3 lớp, không được bỏ lớp nào: (a) điều kiện dừng trong `paapi_decide_irrigation`,
    (b) giới hạn nhịp/chu kỳ trong controller, (c) watchdog cứng trong `main.c`.
12. Các ngưỡng cây là **giả định thử nghiệm**, không phải chuẩn nông học — giữ nguyên ghi chú này trong code.

## 5. Quy trình làm việc

1. Làm theo thứ tự milestone bên dưới; mỗi milestone đọc spec tương ứng.
2. Trong mỗi milestone: tạo header (API) → viết test theo mục "Tiêu chí nghiệm thu" → triển khai `.c` → `make test`.
3. Không tự thêm thư viện ngoài. Không đổi chữ ký API trong spec mà không ghi lý do vào phần "Ghi chú thay đổi" cuối spec.
4. Khi xong milestone: cập nhật mục "Trạng thái" dưới đây.

## 6. Lệnh

```bash
cd firmware && make test                    # test lõi trên máy tính
cd firmware && pio run                      # build firmware
cd firmware && pio run -t upload && pio device monitor
cd web && node --test                       # test logic web (web/paapi.js phải khớp lõi C)
```

Trên máy Windows này không có `gcc`/`make` trong PATH; chạy test qua WSL Ubuntu:

```bash
wsl -d Ubuntu -- sh -c 'cd /mnt/f/IoT/iot/firmware && make test'
```

## 7. Milestone & trạng thái

| # | Nội dung | Spec | Trạng thái |
|---|----------|------|-----------|
| 1 | Lõi tính toán tưới: hồ sơ cây, công thức, dự báo, **hàm quyết định**, controller FSM, unit test | `docs/specs/01-core-irrigation.md` | ☑ xong (2026-11-28) – `make test`: 147 passed, 0 failed (21 nhóm nghiệm thu + 6 test bổ sung) |
| 2 | Firmware ESP-IDF: ADC, relay, NVS, lệnh UART, watchdog | `docs/specs/02-firmware-espidf.md` | ☐ chưa làm |
| 3 | MQTT: nhận profile/stage/weather, gửi telemetry & decision | (chưa viết spec – xem DESIGN.md mục 7, 8) | ☐ |
| 4 | Backend FastAPI + PostgreSQL/Supabase, Weather API → ET0 | (chưa viết spec – DESIGN.md mục 8) | ☐ |
| 5 | Frontend Next.js, Vision AI nhận diện cây | (chưa viết spec – DESIGN.md mục 3) | ☐ |
| 6 | Thực nghiệm so sánh mô hình A–D | (chưa viết spec – DESIGN.md mục 10) | ☐ |
