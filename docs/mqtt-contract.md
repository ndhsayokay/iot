# Giao thức MQTT – dữ liệu thô & điều khiển từ xa

> Bản tạm thời cho web điều khiển (`web/`) và sketch thử nghiệm `mqtt_raw/`.
> Milestone 3 (spec chính thức) sẽ thay thế/hoàn thiện tài liệu này.

Thiết bị chỉ gửi **dữ liệu thô** (ADC). Mọi quy đổi (ADC → %, ngưỡng theo loài cây, trạng thái cây)
được tính ở web bằng cùng công thức với lõi PAAPI (`firmware/components/paapi`).

Tiền tố topic: `paapi/<device_id>/` (mặc định `device_id = esp32-01`). Payload là JSON UTF-8.

| Topic | Chiều | QoS | Retained | Nội dung |
|-------|-------|-----|----------|----------|
| `paapi/<id>/raw` | thiết bị → web | 0 | không | mẫu thô định kỳ (mặc định 2 s) |
| `paapi/<id>/status` | thiết bị → web | 1 | **có** | `"online"` khi kết nối, `"offline"` qua LWT |
| `paapi/<id>/cmd` | web → thiết bị | 1 | không | lệnh điều khiển |
| `paapi/<id>/ack` | thiết bị → web | 1 | không | phản hồi lệnh |
| `paapi/<id>/config` | web → (web, thiết bị) | 1 | **có** | loài cây, giai đoạn, hiệu chuẩn ADC – đồng bộ giữa các trình duyệt |

## `raw`

```json
{"seq": 42, "uptime_ms": 84000, "soil_raw": 2450, "light_raw": 1800, "pump": false, "rssi": -61}
```

| Trường | Kiểu | Ý nghĩa |
|--------|------|---------|
| `seq` | số nguyên | tăng dần mỗi mẫu (phát hiện mất gói / thiết bị khởi động lại) |
| `uptime_ms` | số nguyên | `millis()` của thiết bị |
| `soil_raw` | 0..4095 | ADC cảm biến độ ẩm đất điện dung (GPIO34), median 3 mẫu. **Tăng khi đất khô** |
| `light_raw` | 0..4095 | ADC cảm biến ánh sáng (GPIO35). Module quang trở: **tăng khi tối** |
| `pump` | bool | trạng thái relay bơm thực tế |
| `pump_left_ms` | số nguyên, tuỳ chọn | thời gian bơm còn lại nếu đang bơm |
| `rssi` | dBm, tuỳ chọn | cường độ Wi-Fi |

## `cmd`

Mỗi lệnh có `id` (chuỗi ngẫu nhiên) để ghép với `ack`.

```json
{"id": "k3f9", "cmd": "pump_on", "duration_ms": 5000}
{"id": "k3fa", "cmd": "pump_off"}
{"id": "k3fb", "cmd": "ping"}
```

- `pump_on`: bật bơm `duration_ms`. **Thiết bị tự kẹp** vào `[500, MAX_MANUAL_PUMP_MS]` (sketch: 15 000 ms)
  và tự tắt bằng bộ đếm thời gian của chính nó – không phụ thuộc web hay mạng.
- `pump_off`: tắt bơm ngay.
- `ping`: chỉ trả `ack` (đo độ trễ).

## `ack`

```json
{"id": "k3f9", "cmd": "pump_on", "ok": true, "duration_ms": 5000, "msg": "pump on"}
```

`ok = false` kèm `msg` lý do (vd `"cooldown"`, `"bad json"`, `"unknown cmd"`).

## `config` (retained)

```json
{"plant": "tomato", "stage": "flowering", "dry_raw": 3000, "wet_raw": 1300, "updated_at": "2026-12-08T10:00:00Z"}
```

`plant`/`stage` dùng đúng chuỗi id của lõi PAAPI (`paapi_stage_str`). `dry_raw`/`wet_raw` là giá trị ADC
khi cảm biến ở đất khô hẳn / ngâm nước – dùng cho `paapi_adc_to_moisture_pct`.

## An toàn

- Bơm luôn có giới hạn thời gian **ở thiết bị**; web chỉ là lớp kiểm tra thêm.
- Broker công cộng (EMQX/HiveMQ public) **ai cũng publish được** vào `cmd`: chỉ dùng để thử.
  Triển khai thật cần broker riêng có tài khoản/ACL và TLS.
