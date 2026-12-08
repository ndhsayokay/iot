/*
 * moisture_math.h – Công thức: chuyển đổi ADC, lọc EMA, VPD, FAO-56 ETc.
 */
#ifndef PAAPI_MOISTURE_MATH_H
#define PAAPI_MOISTURE_MATH_H

#include "paapi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Kẹp v vào [lo, hi]. */
float paapi_clampf(float v, float lo, float hi);

/* Đổi giá trị ADC thô sang độ ẩm %: 100·(dry−raw)/(dry−wet), kẹp 0..100.
 * dry_raw == wet_raw → 0. Đúng cả khi dry_raw < wet_raw. */
float paapi_adc_to_moisture_pct(int raw, int dry_raw, int wet_raw);

/* Bộ lọc trung bình trượt hàm mũ. */
typedef struct {
    float alpha; /* 0..1, càng lớn càng bám nhanh */
    float value; /* giá trị đã lọc */
    bool initialized;
} paapi_ema_t;

/* Khởi tạo bộ lọc với hệ số alpha (kẹp 0..1). */
void paapi_ema_init(paapi_ema_t *f, float alpha);
/* Cập nhật mẫu x, trả giá trị đã lọc. Mẫu đầu: y = x; sau đó y = α·x + (1−α)·y. */
float paapi_ema_update(paapi_ema_t *f, float x);
/* Xoá trạng thái (mẫu kế tiếp lại được lấy nguyên). Giữ alpha. */
void paapi_ema_reset(paapi_ema_t *f);

/* Áp suất hơi bão hoà (kPa) ở nhiệt độ T (°C): 0.6108·exp(17.27T/(T+237.3)). */
float paapi_saturation_vapor_pressure_kpa(float temp_c);

/* VPD (kPa) = es(T)·(1 − RH/100), RH kẹp 0..100. */
float paapi_vpd_kpa(float temp_c, float rh_pct);

/* Điều chỉnh ngưỡng tưới (%) theo VPD: VPD > high → +gain·(vpd−high);
 * VPD < low → −gain·(low−vpd); trong khoảng → 0. Kẹp ±vpd_max_adjust_pct. */
float paapi_vpd_threshold_adjustment(float vpd_kpa, const paapi_plant_profile_t *profile,
                                     const paapi_decision_config_t *cfg);

/* Điều chỉnh ngưỡng tưới (%) theo ánh sáng: lux >= high_light_lux → high_light_adjust_pct, ngược lại 0. */
float paapi_light_threshold_adjustment(float lux, const paapi_decision_config_t *cfg);

/* FAO-56: ETc (mm/ngày) = Kc·ET0. Một trong hai ≤ 0 → 0. */
float paapi_crop_et_mm(float et0_mm_per_day, float kc);

/* Lượng nước cần bù (lít) = max(0, ETc − Peff)·diện tích (mm·m² = L). */
float paapi_water_deficit_liters(float etc_mm, float effective_rain_mm, float area_m2);

/* Quy đổi ETc (mm/ngày) sang tốc độ khô (%/giờ) theo độ sâu rễ: etc/root·100/24.
 * Giá trị dự phòng khi chưa có dữ liệu cảm biến; ≤ 0 → 0. */
float paapi_etc_to_drying_rate_pct_per_hour(float etc_mm_per_day, float root_depth_mm);

#ifdef __cplusplus
}
#endif

#endif /* PAAPI_MOISTURE_MATH_H */
