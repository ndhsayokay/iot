# PAAPI Remote – web điều khiển từ xa

Trang web tĩnh (HTML/CSS/JS thuần, không cần build) nhận **dữ liệu thô** từ ESP32 qua MQTT
over WebSocket, tự diễn giải thành trạng thái cây theo hồ sơ PAAPI, và gửi lệnh bơm từ xa.

## Chạy

- Mở `web/index.html` bằng trình duyệt (cần Internet để tải `mqtt.js` từ unpkg), hoặc
  `npx serve web` / `python -m http.server -d web` rồi mở `http://localhost:...`.
- Chưa có ESP32: bấm **Chạy demo** hoặc mở `index.html?demo=1` (thiết bị mô phỏng, `?demo=0` để tắt).
- Có ESP32: nạp `mqtt_raw/mqtt_raw.ino`, trong **Cài đặt** điền broker WebSocket và Device ID trùng sketch.

## Chức năng

| Phần | Nội dung |
|------|----------|
| Trạng thái cây | Chưa kết nối / Thiết bị offline / Mất tín hiệu / Cảm biến lỗi / Quá ẩm / Thiếu nước nghiêm trọng / Cần tưới / Sắp cần tưới / Đủ ẩm / Bình thường – thứ tự ưu tiên an toàn giống `paapi_decide_irrigation` |
| Chỉ số | độ ẩm % (EMA α = 0.2 trên ADC), ADC thô, tốc độ khô %/giờ (hồi quy 1 giờ, bỏ qua giai đoạn vừa bơm + chờ thấm), dự báo 1 giờ, ánh sáng tương đối, bơm + đếm ngược, tuổi mẫu, RSSI |
| Biểu đồ | độ ẩm 15 phút / 1 giờ / 6 giờ, đường ngưỡng của cây, dải lúc bơm, rê chuột xem từng mẫu, bảng 60 mẫu gần nhất |
| Điều khiển | tưới N giây (tối đa = nhịp bơm của hồ sơ, gợi ý theo `paapi_compute_pump_duration_ms`), dừng bơm, ping; hỏi xác nhận khi đất đã úng/đủ ẩm/cảm biến lỗi |
| Hồ sơ cây | chọn loài + giai đoạn; đồng bộ qua topic `config` (retained) giữa các trình duyệt |
| Thông báo | nhật ký sự kiện + thông báo trình duyệt khi trạng thái xấu đi (giữ ≥ 5 s mới báo để chống nhảy quanh ngưỡng) |
| Hiệu chuẩn | ADC khô/ướt (nút “lấy ADC hiện tại”), dải ADC hợp lệ, chiều cảm biến sáng |

Lịch sử 6 giờ, nhật ký và cài đặt lưu trong `localStorage` của trình duyệt (kể cả mật khẩu broker – chỉ dùng trên máy tin cậy).

## Tệp

- `paapi.js` – bản JS của hồ sơ cây và công thức lõi (`firmware/components/paapi`). **Sửa ngưỡng/công thức ở C thì sửa ở đây cho khớp.** Ngưỡng cây là giả định thử nghiệm, không phải chuẩn nông học.
- `app.js` – MQTT, giao diện, biểu đồ, lệnh. `simulator.js` – thiết bị giả cho demo.
- `test/paapi.test.js` – test logic: `cd web && node --test`.

Giao thức MQTT: `docs/mqtt-contract.md`.
