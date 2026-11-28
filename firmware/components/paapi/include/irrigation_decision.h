/*
 * irrigation_decision.h – Hàm quyết định tưới PAAPI (thuần, không trạng thái).
 *
 * Mọi hàm nhận hồ sơ HIỆU LỰC (đã paapi_apply_growth_stage).
 */
#ifndef PAAPI_IRRIGATION_DECISION_H
#define PAAPI_IRRIGATION_DECISION_H

#include "paapi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Gán giá trị mặc định cho cấu hình quyết định (spec 01 §1.5). */
void paapi_decision_config_default(paapi_decision_config_t *cfg);

/* Ngưỡng bắt đầu tưới hiệu lực (%): min_moisture + điều chỉnh VPD/ánh sáng,
 * kẹp vào [critical, max(critical, target − threshold_target_gap_pct)].
 * sensor hoặc cfg có thể NULL (không điều chỉnh / cấu hình mặc định). */
float paapi_effective_threshold(const paapi_plant_profile_t *plant, const paapi_sensor_t *sensor,
                                const paapi_decision_config_t *cfg);

/* Thời gian bơm một nhịp (ms) để đưa độ ẩm từ moisture lên target với hệ số
 * gain_pct_per_sec (%/s; ≤ 0 → default_gain). Kẹp [min_pump_ms, max(min_pump_ms, max_pump_duration_ms)].
 * Trả 0 nếu moisture >= target. */
uint32_t paapi_compute_pump_duration_ms(float moisture, float target, float gain_pct_per_sec,
                                        const paapi_plant_profile_t *plant, const paapi_decision_config_t *cfg);

/* true nếu có thể an toàn hoãn tưới chờ mưa (spec 01 §5.3). */
bool paapi_can_safely_wait_for_rain(float moisture, const paapi_plant_profile_t *plant,
                                    const paapi_weather_t *weather, float drying_rate_pct_per_hour,
                                    const paapi_decision_config_t *cfg);

/* Quyết định tưới theo thứ tự ưu tiên spec 01 §5.4. weather/history có thể NULL
 * (coi như không có thời tiết / chưa có lịch sử). cfg NULL → mặc định. */
paapi_decision_t paapi_decide_irrigation(const paapi_plant_profile_t *plant, const paapi_sensor_t *sensor,
                                         const paapi_weather_t *weather, const paapi_history_t *history,
                                         const paapi_decision_config_t *cfg);

#ifdef __cplusplus
}
#endif

#endif /* PAAPI_IRRIGATION_DECISION_H */
