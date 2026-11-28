# Spec 01 – Lõi tính toán tưới PAAPI (C99)

**Mục tiêu:** thư viện `components/paapi` cung cấp hàm tính toán **có nên tưới không, vì sao, và bơm bao lâu**
từ hồ sơ cây + cảm biến + thời tiết + lịch sử, cùng bộ điều khiển chu kỳ tưới ngắt quãng có tự học.
Thư viện là C thuần, chạy được cả trên ESP32 và trên máy tính để test.

Thứ tự triển khai đề xuất: §1 kiểu dữ liệu → §2 hồ sơ cây → §3 công thức → §4 bộ dự báo →
§5 hàm quyết định → §6 controller → §7 test.

---

## 1. Kiểu dữ liệu – `paapi_types.h`

### 1.1 `paapi_growth_stage_t`
`PAAPI_STAGE_DEFAULT = 0, SEEDLING, VEGETATIVE, FLOWERING, FRUITING, LATE_SEASON, PAAPI_STAGE_COUNT`
Chuỗi tương ứng: `default seedling vegetative flowering fruiting late_season`.

### 1.2 `paapi_plant_profile_t` (hồ sơ một loài)

| Trường | Kiểu | Ý nghĩa |
|--------|------|---------|
| `id` | `char[16]` | mã loài, vd `"tomato"` |
| `name` | `char[32]` | tên hiển thị (ASCII) |
| `critical_moisture` | float % | dưới mức này: thiếu nước nghiêm trọng |
| `min_moisture` | float % | ngưỡng bắt đầu tưới |
| `target_moisture` | float % | mục tiêu sau tưới |
| `max_moisture` | float % | giới hạn trên (úng) |
| `crop_coefficient` | float | Kc FAO-56 |
| `min_watering_interval_ms` | uint32 | khoảng nghỉ tối thiểu giữa 2 chu kỳ |
| `max_pump_duration_ms` | uint32 | bơm tối đa cho **một nhịp** |
| `soaking_duration_ms` | uint32 | chờ thấm giữa các nhịp |
| `max_pulses_per_cycle` | uint8 | số nhịp tối đa / chu kỳ |
| `rain_exposed` | bool | chậu hứng được mưa |
| `vpd_low_kpa`, `vpd_high_kpa` | float | khoảng VPD thích hợp |
| `root_depth_mm` | float | độ sâu vùng rễ |

### 1.3 `paapi_growth_stage_profile_t`
`{ stage, min_moisture, target_moisture, water_factor }`

### 1.4 Đầu vào

`paapi_sensor_t`: `soil_valid, soil_moisture_pct (đã lọc EMA), air_valid, air_temp_c, air_humidity_pct, light_valid, light_lux`

`paapi_weather_t`: `valid, rain_probability (0..1), expected_rain_mm, hours_until_rain, et0_mm_per_day (<=0 = không có)`

`paapi_history_t`:
`now_ms, has_watered, last_watering_end_ms, irrigation_gain_pct_per_sec (K_i, 0 = chưa học),
prediction_valid, predicted_moisture_pct, drying_rate_pct_per_hour (r_i, >0 = đang khô),
pump_on_today_ms, consecutive_no_response`

### 1.5 `paapi_decision_config_t` và giá trị mặc định
Hàm `void paapi_decision_config_default(paapi_decision_config_t *cfg)` gán:

| Trường | Mặc định |
|--------|---------|
| `max_pump_per_day_ms` | 300 000 (5 phút) |
| `max_no_response` | 3 |
| `min_pump_ms` | 1000 |
| `sensor_min_valid_pct` / `sensor_max_valid_pct` | 0 / 100 |
| `vpd_gain_pct_per_kpa` | 4.0 |
| `vpd_max_adjust_pct` | 5.0 |
| `high_light_lux` | 40 000 |
| `high_light_adjust_pct` | 2.0 |
| `threshold_target_gap_pct` | 5.0 |
| `critical_pulse_fraction` | 0.5 |
| `rain_probability_min` | 0.6 |
| `rain_min_useful_mm` | 2.0 |
| `max_rain_wait_hours` | 6.0 |
| `default_gain_pct_per_sec` | 1.0 |

### 1.6 Đầu ra

`paapi_action_t`: `STOP_AND_ALERT, MONITOR, WAIT, RAIN_DELAY, WATER, WATER_LIMITED`

`paapi_reason_t`: `SENSOR_INVALID, DAILY_PUMP_LIMIT, NO_MOISTURE_RESPONSE, ABOVE_MAX, ABOVE_THRESHOLD,
TARGET_REACHED, CRITICAL, CRITICAL_SOAKING, BELOW_THRESHOLD, PREDICTED_BELOW_THRESHOLD,
INTERVAL_NOT_REACHED, RAIN_EXPECTED`

`paapi_decision_t`: `action, reason, moisture, threshold (NAN khi dừng vì an toàn), target, predicted (NAN nếu không có), pump_duration_ms (>0 chỉ khi WATER/WATER_LIMITED)`

Hàm chuỗi: `paapi_action_str()` → `"STOP_AND_ALERT"…`, `paapi_reason_str()` → snake_case (`"below_threshold"`…),
`paapi_stage_str()`, `bool paapi_stage_from_str(const char*, paapi_growth_stage_t*)`.

---

## 2. Hồ sơ cây – `plant_profiles.h/.c`

```c
const paapi_plant_profile_t *paapi_builtin_profiles(uint8_t *count);
const paapi_plant_profile_t *paapi_find_builtin_profile(const char *id);          /* NULL nếu không có */
const paapi_growth_stage_profile_t *paapi_find_growth_stage(const char *plant_id, paapi_growth_stage_t s);
paapi_plant_profile_t paapi_apply_growth_stage(const paapi_plant_profile_t *base, paapi_growth_stage_t s);
bool paapi_validate_profile(const paapi_plant_profile_t *p);
```

### 2.1 Bảng dựng sẵn (dùng designated initializer, giả định thử nghiệm)

| id | name | crit | min | target | max | Kc | interval | maxPump | soak | pulses | mưa | VPD | rễ mm |
|----|------|-----:|----:|-------:|----:|---:|---------:|--------:|-----:|------:|:---:|-----|-----:|
| cactus | Xuong rong | 5 | 15 | 40 | 60 | 0.30 | 48 h | 4000 | 3 min | 2 | không | 1.0–2.5 | 100 |
| snake_plant | Luoi ho | 10 | 20 | 45 | 65 | 0.30 | 24 h | 4000 | 3 min | 2 | không | 0.8–2.0 | 150 |
| tomato | Ca chua | 25 | 45 | 70 | 85 | 1.15 | 4 h | 5000 | 2 min | 3 | có | 0.8–1.2 | 300 |
| lettuce | Xa lach | 30 | 50 | 75 | 90 | 1.00 | 3 h | 5000 | 2 min | 3 | có | 0.6–1.0 | 150 |
| basil | Hung que | 25 | 45 | 70 | 85 | 1.00 | 4 h | 5000 | 2 min | 3 | có | 0.8–1.2 | 200 |

### 2.2 Giai đoạn cà chua

| stage | min | target | water_factor |
|-------|----:|-------:|------------:|
| SEEDLING | 40 | 60 | 0.7 |
| VEGETATIVE | 45 | 65 | 1.0 |
| FLOWERING | 50 | 70 | 1.2 |
| FRUITING | 50 | 75 | 1.3 |
| LATE_SEASON | 40 | 65 | 0.9 |

### 2.3 `paapi_apply_growth_stage`
- Không có bảng cho loài/stage hoặc stage = DEFAULT → trả bản sao nguyên vẹn.
- Có → thay `min`, `target`; `Kc = Kc_gốc × water_factor`; giữ nguyên `critical`, `max`.
- Sau đó ép bất biến: nếu `target >= max` → `target = max − 1`; nếu `min <= critical` → `min = critical + 1`.

### 2.4 `paapi_validate_profile`
Trả `true` khi: `id`, `name` có ký tự `'\0'` trong mảng; `0 <= critical < min < target < max <= 100`;
`max_pump_duration_ms > 0`, `soaking_duration_ms > 0`, `max_pulses_per_cycle > 0`, `Kc > 0`.
(Dùng để loại dữ liệu NVS hỏng.)

---

## 3. Công thức – `moisture_math.h/.c`

| Hàm | Công thức |
|-----|-----------|
| `float paapi_clampf(v, lo, hi)` | kẹp |
| `float paapi_adc_to_moisture_pct(int raw, int dry_raw, int wet_raw)` | `100·(dry−raw)/(dry−wet)`, kẹp 0..100; `dry == wet` → 0. Phải đúng cả khi `dry < wet` |
| `paapi_ema_t {alpha, value, initialized}` + `paapi_ema_init / paapi_ema_update / paapi_ema_reset` | mẫu đầu: `y = x`; sau đó `y = α·x + (1−α)·y` |
| `paapi_saturation_vapor_pressure_kpa(T)` | `0.6108·exp(17.27T/(T+237.3))` |
| `paapi_vpd_kpa(T, RH)` | `es(T)·(1 − RH/100)`, RH kẹp 0..100 |
| `paapi_vpd_threshold_adjustment(vpd, profile, cfg)` | `vpd > high`: `+gain·(vpd−high)`; `vpd < low`: `−gain·(low−vpd)`; còn lại 0; kẹp `±vpd_max_adjust_pct` |
| `paapi_light_threshold_adjustment(lux, cfg)` | `lux >= high_light_lux ? high_light_adjust_pct : 0` |
| `paapi_crop_et_mm(et0, kc)` | `kc·et0`; nếu một trong hai ≤ 0 → 0 |
| `paapi_water_deficit_liters(etc, peff, area_m2)` | `max(0, etc − peff)·area` (mm·m² = L) |
| `paapi_etc_to_drying_rate_pct_per_hour(etc, root_mm)` | `etc/root·100/24`; ≤0 → 0 (giá trị dự phòng, cảm biến là nguồn kiểm chứng) |

---

## 4. Bộ dự báo độ ẩm – `moisture_predictor.h/.c`

Hồi quy tuyến tính bình phương tối thiểu trên ring buffer `PAAPI_PREDICTOR_CAPACITY = 32` mẫu `(t_ms, moisture)`.

```c
typedef struct { uint32_t t_ms[32]; float moisture[32]; uint8_t count, head, min_samples; uint32_t min_span_ms; } paapi_predictor_t;
void  paapi_predictor_init(paapi_predictor_t *p, uint8_t min_samples, uint32_t min_span_ms);
void  paapi_predictor_reset(paapi_predictor_t *p);
void  paapi_predictor_add(paapi_predictor_t *p, uint32_t t_ms, float moisture_pct);
bool  paapi_predictor_valid(const paapi_predictor_t *p);            /* count >= min_samples && span >= min_span_ms */
float paapi_predictor_slope_pct_per_hour(const paapi_predictor_t *p); /* âm = đang khô; 0 nếu không fit được */
float paapi_predictor_predict_at(const paapi_predictor_t *p, uint32_t at_ms); /* NAN nếu không fit được */
```

Yêu cầu:
- Trục x = **số giờ so với mẫu mới nhất** (≤ 0), tính bằng `(uint32_t)(t_newest − t_i)` để chịu tràn `millis`.
  Tính tổng bằng `double` để tránh mất chính xác.
- `predict_at`: `intercept + slope · hours_ahead`, với `hours_ahead = (int32_t)(at − t_newest) / 3.6e6`.
- Mặc định controller dùng `min_samples = 6`, `min_span_ms = 30 phút`.

---

## 5. ⭐ Hàm quyết định – `irrigation_decision.h/.c`

Đây là đầu ra chính của milestone. Hàm **thuần**: không trạng thái, không tác dụng phụ.

```c
float    paapi_effective_threshold(const paapi_plant_profile_t *plant, const paapi_sensor_t *sensor,
                                   const paapi_decision_config_t *cfg);
uint32_t paapi_compute_pump_duration_ms(float moisture, float target, float gain_pct_per_sec,
                                        const paapi_plant_profile_t *plant, const paapi_decision_config_t *cfg);
bool     paapi_can_safely_wait_for_rain(float moisture, const paapi_plant_profile_t *plant,
                                        const paapi_weather_t *weather, float drying_rate_pct_per_hour,
                                        const paapi_decision_config_t *cfg);
paapi_decision_t paapi_decide_irrigation(const paapi_plant_profile_t *plant, const paapi_sensor_t *sensor,
                                         const paapi_weather_t *weather, const paapi_history_t *history,
                                         const paapi_decision_config_t *cfg);   /* cfg NULL → mặc định */
```
`plant` truyền vào là hồ sơ **hiệu lực** (đã `paapi_apply_growth_stage`).

### 5.1 Ngưỡng hiệu lực
```
threshold = min_moisture
          + (air_valid   ? vpd_adjustment(vpd_kpa(T, RH)) : 0)
          + (light_valid ? light_adjustment(lux)          : 0)
upper = max(critical, target − threshold_target_gap_pct)
threshold = clamp(threshold, critical, upper)
```

### 5.2 Thời gian bơm một nhịp
```
deficit = target − moisture;  deficit <= 0 → return 0
gain    = gain_pct_per_sec > 0 ? gain_pct_per_sec : default_gain_pct_per_sec
ms      = deficit / gain × 1000, kẹp [min_pump_ms, max(min_pump_ms, max_pump_duration_ms)]
```

### 5.3 Chờ mưa an toàn — trả `true` chỉ khi TẤT CẢ:
`weather->valid`, `plant->rain_exposed`, `rain_probability >= rain_probability_min`,
`expected_rain_mm >= rain_min_useful_mm`, `0 <= hours_until_rain <= max_rain_wait_hours`, và
nếu `drying_rate > 0`: `hours_until_rain < (moisture − critical) / drying_rate`.

### 5.4 Thứ tự quyết định (phải đúng thứ tự này)

Ký hiệu: `m = sensor->soil_moisture_pct`, `pred = prediction_valid ? predicted : NAN`,
`since_last = has_watered ? (uint32_t)(now − last_watering_end) : UINT32_MAX`.

| # | Điều kiện | action | reason | pump |
|---|-----------|--------|--------|------|
| 1a | `!soil_valid` hoặc `isnan(m)` hoặc `m` ngoài `[sensor_min, sensor_max]` | STOP_AND_ALERT | SENSOR_INVALID | 0 |
| 1b | `pump_on_today_ms >= max_pump_per_day_ms` | STOP_AND_ALERT | DAILY_PUMP_LIMIT | 0 |
| 1c | `consecutive_no_response >= max_no_response` | STOP_AND_ALERT | NO_MOISTURE_RESPONSE | 0 |
| 2 | `m >= max_moisture` | MONITOR | ABOVE_MAX | 0 |
| 3a | `m <= critical` và `since_last < soaking_duration_ms` | WAIT | CRITICAL_SOAKING | 0 |
| 3b | `m <= critical` (**bỏ qua khoảng nghỉ**) | WATER_LIMITED | CRITICAL | `min(duration(m), max(min_pump, max_pump × critical_pulse_fraction))` |
| 4 | `m > threshold` và không (`pred` hợp lệ và `pred <= threshold`) | MONITOR | ABOVE_THRESHOLD | 0 |
| 5 | `since_last < min_watering_interval_ms` | WAIT | INTERVAL_NOT_REACHED | 0 |
| 6 | `paapi_can_safely_wait_for_rain(...)` | RAIN_DELAY | RAIN_EXPECTED | 0 |
| 7a | `duration == 0` (m ≥ target) | MONITOR | TARGET_REACHED | 0 |
| 7b | còn lại | WATER | BELOW_THRESHOLD nếu `m <= threshold`, ngược lại PREDICTED_BELOW_THRESHOLD | `duration(m)` |

Lý do thiết kế (ghi vào comment): ở mức nguy cấp đất thường thấm kém nên chỉ bơm nhịp ngắn và vẫn chờ thấm;
bơm khi đất đã ≥ max là nguy cơ úng nên không bao giờ tưới.

---

## 6. Controller chu kỳ tưới – `irrigation_controller.h/.c`

FSM tưới ngắt quãng + tự học. Không chạm phần cứng: `main.c` đọc `pump_on` trong output để bật relay.

### 6.1 Cấu hình (`paapi_controller_config_default`)

| Trường | Mặc định |
|--------|---------|
| `decision` | `paapi_decision_config_default` |
| `decision_interval_ms` | 60 000 |
| `predictor_sample_interval_ms` | 300 000 (5 phút) |
| `prediction_horizon_ms` | 7 200 000 (2 giờ) |
| `target_tolerance_pct` | 2.0 |
| `min_response_pct` | 1.0 |
| `gain_learning_rate` | 0.3 |
| `min_gain_pct_per_sec` / `max_gain_pct_per_sec` | 0.05 / 20.0 |

### 6.2 API
```c
typedef enum { PAAPI_CTRL_IDLE, PAAPI_CTRL_PUMPING, PAAPI_CTRL_SOAKING, PAAPI_CTRL_ALERT } paapi_ctrl_state_t;
typedef struct { bool pump_on; paapi_ctrl_state_t state; bool decision_updated; paapi_decision_t last_decision; } paapi_ctrl_output_t;
typedef struct { /* toàn bộ trạng thái, gồm paapi_predictor_t */ } paapi_controller_t;

void  paapi_controller_init(paapi_controller_t *c, const paapi_controller_config_t *cfg); /* cfg NULL → mặc định */
void  paapi_controller_set_plant(paapi_controller_t *c, const paapi_plant_profile_t *effective);
paapi_ctrl_output_t paapi_controller_update(paapi_controller_t *c, uint32_t now_ms,
                                            const paapi_sensor_t *s, const paapi_weather_t *w);
void  paapi_controller_clear_alert(paapi_controller_t *c);
float paapi_controller_learned_gain(const paapi_controller_t *c);
void  paapi_controller_set_learned_gain(paapi_controller_t *c, float g); /* g<=0 → 0 (chưa học), còn lại kẹp */
float paapi_controller_drying_rate(const paapi_controller_t *c);
paapi_history_t paapi_controller_build_history(paapi_controller_t *c, uint32_t now_ms, const paapi_weather_t *w);
```

### 6.3 Hành vi

- **Chưa có plant** → `pump_on = false`, không làm gì.
- **Lần `update` đầu tiên** sau `init` / `set_plant` / `clear_alert`: chạy quyết định ngay (không đợi `decision_interval`).
- `set_plant` khi đang PUMPING/SOAKING → về IDLE (huỷ chu kỳ).
- **Bộ đếm ngày:** khi `(now − day_start) >= 24h` → `day_start = now`, `pump_on_today = 0`.

**IDLE**
1. Nếu `soil_valid` và (chưa có mẫu hoặc đã qua `predictor_sample_interval_ms`) → thêm mẫu vào predictor, nhớ `last_sample_moisture`.
2. Nếu đến lượt quyết định: `h = build_history()`, `d = paapi_decide_irrigation(...)`, lưu `last_decision`, `decision_updated = true`.
   - `STOP_AND_ALERT` → ALERT.
   - `WATER` / `WATER_LIMITED` → reset số nhịp, `start_pulse(d.pump_duration_ms, limited = (action == WATER_LIMITED))`.

**start_pulse(ms, limited)**: cắt `ms` theo quỹ còn lại trong ngày (`max_pump_per_day − pump_on_today`);
nếu còn 0 → ALERT với DAILY_PUMP_LIMIT. Ngược lại → PUMPING, nhớ `pulse_start`, `pulse_duration`,
`moisture_before`, tăng `pulse_count`, nhớ cờ `limited` cho cả chu kỳ.

**PUMPING**
- `!soil_valid` → kết thúc nhịp (cộng thời gian đã bơm), ALERT với SENSOR_INVALID.
- Hết `pulse_duration` → cộng vào `pump_on_today`, chuyển SOAKING, `soak_end = now + soaking_duration_ms`.

**SOAKING** (khi `now` đạt `soak_end`, so sánh bằng `(int32_t)(now − soak_end) >= 0`)
1. `!soil_valid` → kết thúc chu kỳ, ALERT SENSOR_INVALID.
2. Tự học: `rise = m − moisture_before`, `sec = pulse_duration/1000`.
   - `rise < min_response_pct` → `no_response++`.
   - ngược lại `no_response = 0`; `observed = clamp(rise/sec, min_gain, max_gain)`;
     `gain = (gain <= 0) ? observed : (1−lr)·gain + lr·observed`.
3. `no_response >= max_no_response` → kết thúc chu kỳ, ALERT NO_MOISTURE_RESPONSE.
4. Kết thúc chu kỳ nếu `m >= target − target_tolerance` hoặc `m >= max` hoặc `pulse_count >= max_pulses_per_cycle`.
5. Ngược lại tính nhịp tiếp `paapi_compute_pump_duration_ms(m, target, gain…)`; nếu chu kỳ `limited` thì cắt về
   `max(min_pump, max_pump × critical_pulse_fraction)`; `0` → kết thúc chu kỳ; còn lại `start_pulse`.

**Kết thúc chu kỳ**: IDLE, `has_watered = true`, `last_watering_end = now`, `last_decision_time = now`,
`pulse_count = 0`, **reset predictor** (đường khô tự nhiên bị gián đoạn).

**ALERT**: không bơm cho tới `paapi_controller_clear_alert()` (đặt IDLE, `no_response = 0`, quyết định lại ngay).

**build_history**
- Predictor `valid` → `drying_rate = −slope`, `predicted = predict_at(now + horizon)`, `prediction_valid = !isnan`.
- Ngược lại nếu `weather->valid && et0 > 0` và đã có mẫu → dự phòng FAO-56:
  `drying_rate = etc_to_drying_rate(crop_et(et0, Kc), root_depth)`,
  `predicted = last_sample_moisture − drying_rate × horizon_giờ`, `prediction_valid = true`.
- Ngược lại `prediction_valid = false`, `predicted = NAN`, `drying_rate = 0`.
- Lưu `drying_rate` vào controller để đọc qua `paapi_controller_drying_rate`.

`pump_on` trong output = `state == PUMPING`.

---

## 7. Test – `test/test_paapi.c` + `Makefile`

- Framework test tự viết bằng macro (`CHECK`, `CHECK_NEAR`), in tên test, cuối cùng in `N passed, M failed`,
  `return` khác 0 nếu có lỗi.
- `Makefile`: `make test` biên dịch `components/paapi/src/*.c` + `test/test_paapi.c` bằng
  `gcc -std=c99 -Wall -Wextra -Werror -pedantic -O1 -g -Icomponents/paapi/include ... -lm`, rồi chạy. `make clean`.
- Helper gợi ý: `soil(pct)` tạo sensor hợp lệ; `fresh_history(now)` với `has_watered = false`, không có dự báo;
  `no_weather()`; `SimPot {moisture, gain_pct_per_sec, dry_pct_per_hour, responsive}` với
  `step(dt, pump_on)`: tăng `gain·dt/1000` khi bơm (nếu responsive), giảm `dry·dt/3.6e6`, kẹp 0..100.

### 7.1 Tiêu chí nghiệm thu (tất cả phải qua)

`H = 3 600 000 ms`. Dùng cấu hình mặc định nếu không nói khác.

**Công thức**
1. ADC (dry 3000, wet 1300): 3000→0, 1300→100, 2150→50, 3500→0 (kẹp), 900→100 (kẹp).
2. EMA α=0.5: 40 → 40; 50 → 45; 50 → 47.5.
3. `es(25) ≈ 3.168` (±0.005); `vpd(25, 50) ≈ 1.584` (±0.005).
4. FAO-56: `crop_et(4.0, 1.15) = 4.60`; `water_deficit(4.60, 1.0, 0.10) = 0.36 L`; `water_deficit(4.60, 10, 0.10) = 0`.

**Hồ sơ**
5. Có đúng 5 hồ sơ, tất cả `validate == true`; `find("nope") == NULL`.
6. Cà chua FLOWERING → min 50, target 70, Kc = 1.15×1.2, vẫn hợp lệ. Xương rồng + FLOWERING → min giữ 15.
   `stage_from_str("fruiting")` = FRUITING; `"xyz"` → false.

**Hàm quyết định**
7. Cùng độ ẩm 38%: tomato → WATER / BELOW_THRESHOLD / threshold 45; lettuce → WATER; cactus → MONITOR; snake_plant → MONITOR.
8. `compute_pump_duration` (tomato, maxPump 5000): (68→70, gain 1) = 2000; (38→70, gain 1) = 5000;
   (69.8→70, gain 1) = 1000; (66→70, gain 2) = 2000; (66→70, gain 0) = 4000; (75→70) = 0.
9. Cảm biến: `soil_valid=false` → STOP_AND_ALERT; m=130 → SENSOR_INVALID; m=NAN → STOP_AND_ALERT.
10. `pump_on_today = max_pump_per_day` → DAILY_PUMP_LIMIT; `consecutive_no_response = 3` → NO_MOISTURE_RESPONSE.
11. tomato m=90 → MONITOR / ABOVE_MAX.
12. now=100H, tưới xong lúc 99H, m=40 → WAIT / INTERVAL_NOT_REACHED; tưới xong lúc 95H → WATER.
13. Nguy cấp: now=100H, m=20, tưới xong cách 1 phút → WAIT / CRITICAL_SOAKING; cách 10 phút → WATER_LIMITED, pump = 2500.
14. Dự báo: m=48, predicted 42 → WATER / PREDICTED_BELOW_THRESHOLD; predicted 47 → MONITOR.
15. VPD: m=47, không khí 35 °C / 30% → threshold = 50 (+5 kẹp) → WATER. Với hồ sơ tomato sửa `min = 64`,
    `effective_threshold <= 65` (target − 5).
16. Mưa (tomato, m=40, P=0.8, 5 mm, sau 2 h, drying 2 %/h) → RAIN_DELAY; drying 10 %/h → WATER;
    `rain_exposed = false` → WATER; `expected_rain_mm = 0.5` → WATER.

**Bộ dự báo**
17. 10 mẫu cách nhau 10 phút, bắt đầu `t0 = 4 000 000 000` (kiểm tra tràn uint32), độ ẩm `60 − 0.5·i`:
    `valid`, slope = −3.0 %/h (±1e-3), `predict_at(t_last + 2H) = 49.5` (±0.01).

**Controller** (mô phỏng với `dt = 100 ms`, `now` bắt đầu 1000)
18. tomato, SimPot{38%, 3 %/s, khô 1 %/h}, chạy 20 phút: có đi qua SOAKING; kết thúc ở IDLE;
    độ ẩm cuối trong [67, 85]; gain học được ≈ 3.0 (±0.3); tổng thời gian bơm ≤ 3 × 5000 + 200 ms.
19. SimPot không phản hồi (bơm không làm tăng độ ẩm), chạy 30 phút → ALERT / NO_MOISTURE_RESPONSE;
    sau `clear_alert` → IDLE.
20. tomato m=38: update(1000) → `pump_on = true`; update(1500) với `soil_valid = false` → `pump_on = false`, ALERT.
21. cactus m=38: update đầu tiên → `pump_on = false`, `decision_updated = true`, action MONITOR.

---

## 8. Định nghĩa hoàn thành (Definition of Done)

- [x] Cấu trúc thư mục đúng CLAUDE.md §3; `components/paapi/CMakeLists.txt` đăng ký component ESP-IDF
      (`idf_component_register(SRCS ... INCLUDE_DIRS "include")`).
- [x] `make test` qua toàn bộ 21 nhóm tiêu chí, không cảnh báo với `-Werror -pedantic`.
- [x] Không có include ESP-IDF trong `components/paapi`.
- [x] Mọi hàm public có comment mô tả đơn vị và ý nghĩa giá trị trả về.
- [x] Cập nhật bảng trạng thái trong CLAUDE.md.

## Ghi chú thay đổi

**2026-11-28 – triển khai milestone 1** (`make test`: 147 passed, 0 failed; gcc trong WSL Ubuntu).

Không đổi chữ ký API nào trong spec. Những điểm spec chưa nói rõ được triển khai như sau:

1. **Vị trí khai báo:** `paapi_decision_config_default` nằm trong `irrigation_decision.h`.
   `paapi_controller_config_t` và `paapi_controller_config_default()` nằm trong `irrigation_controller.h`
   (spec §6.1 nêu tên hàm nhưng không có chữ ký). Hàm chuỗi enum được triển khai ở `src/paapi_types.c`.
2. **Con trỏ NULL:** hàm quyết định coi `weather == NULL` là không có thời tiết, `history == NULL` là
   chưa có lịch sử, `sensor == NULL` là cảm biến hỏng. `cfg == NULL` dùng cấu hình mặc định cho mọi hàm
   nhận `cfg`, không riêng `paapi_decide_irrigation`.
3. **`set_plant` với hồ sơ không hợp lệ** (`paapi_validate_profile = false`) hoặc NULL: bỏ hồ sơ hiện tại,
   controller không bơm. Đây là lớp an toàn thêm, có test `TX_controller_no_or_invalid_plant`.
4. **Mất cảm biến khi đang PUMPING:** cộng phần đã bơm vào `pump_on_today`, rồi **kết thúc chu kỳ**
   (`has_watered = true`, reset predictor) trước khi vào ALERT, giống cách xử lý ở SOAKING. Nước đã thực sự
   được bơm, nên khoảng nghỉ vẫn phải tính từ lúc đó.
5. **Hết quỹ bơm ngày giữa chu kỳ** (`start_pulse` từ SOAKING với quỹ = 0): kết thúc chu kỳ rồi ALERT DAILY_PUMP_LIMIT.
6. **ALERT do controller sinh ra** (sensor/no_response/daily limit): `last_decision` được ghi
   `{STOP_AND_ALERT, reason, m, threshold = NAN}` và `decision_updated = true`, để `main.c` in được lý do.
7. **`last_decision` trước lần quyết định đầu tiên:** `MONITOR / ABOVE_THRESHOLD` với các trường số là NAN.
   Spec không có `REASON_NONE` nên không thêm giá trị enum mới. Dùng `decision_updated` để biết khi nào giá trị có nghĩa.
8. **Làm tròn:** thời gian bơm được làm tròn tới ms gần nhất (`+0.5f`), tránh sai số float như 1999 thay cho 2000.
9. **Tiêu chí 17** với `t0 = 4 000 000 000` thực ra không vượt 2³² (t_last ≈ 4.0054e9). Vì vậy có thêm
   `TX_predictor_wraparound` với chuỗi mẫu thực sự vượt mốc tràn. Test gốc giữ nguyên.
10. **Test bổ sung:** `TX_controller_learned_gain_setter`, `TX_controller_fao56_fallback` (dự phòng FAO-56
    trong `build_history`), `TX_strings`.
