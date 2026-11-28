/*
 * irrigation_decision.c – Hàm quyết định tưới PAAPI (thuần, không trạng thái).
 */
#include <math.h>
#include <stddef.h>

#include "irrigation_decision.h"
#include "moisture_math.h"

void paapi_decision_config_default(paapi_decision_config_t *cfg)
{
    cfg->max_pump_per_day_ms = 300000u; /* 5 phút */
    cfg->max_no_response = 3;
    cfg->min_pump_ms = 1000u;
    cfg->sensor_min_valid_pct = 0.0f;
    cfg->sensor_max_valid_pct = 100.0f;
    cfg->vpd_gain_pct_per_kpa = 4.0f;
    cfg->vpd_max_adjust_pct = 5.0f;
    cfg->high_light_lux = 40000.0f;
    cfg->high_light_adjust_pct = 2.0f;
    cfg->threshold_target_gap_pct = 5.0f;
    cfg->critical_pulse_fraction = 0.5f;
    cfg->rain_probability_min = 0.6f;
    cfg->rain_min_useful_mm = 2.0f;
    cfg->max_rain_wait_hours = 6.0f;
    cfg->default_gain_pct_per_sec = 1.0f;
}

/* Trả cfg nếu khác NULL, ngược lại ghi mặc định vào *storage. */
static const paapi_decision_config_t *resolve_cfg(const paapi_decision_config_t *cfg,
                                                  paapi_decision_config_t *storage)
{
    if (cfg != NULL) {
        return cfg;
    }
    paapi_decision_config_default(storage);
    return storage;
}

float paapi_effective_threshold(const paapi_plant_profile_t *plant, const paapi_sensor_t *sensor,
                                const paapi_decision_config_t *cfg)
{
    paapi_decision_config_t def;
    float threshold = plant->min_moisture;
    float upper;

    cfg = resolve_cfg(cfg, &def);
    if (sensor != NULL && sensor->air_valid) {
        threshold += paapi_vpd_threshold_adjustment(
            paapi_vpd_kpa(sensor->air_temp_c, sensor->air_humidity_pct), plant, cfg);
    }
    if (sensor != NULL && sensor->light_valid) {
        threshold += paapi_light_threshold_adjustment(sensor->light_lux, cfg);
    }
    upper = plant->target_moisture - cfg->threshold_target_gap_pct;
    if (upper < plant->critical_moisture) {
        upper = plant->critical_moisture;
    }
    return paapi_clampf(threshold, plant->critical_moisture, upper);
}

uint32_t paapi_compute_pump_duration_ms(float moisture, float target, float gain_pct_per_sec,
                                        const paapi_plant_profile_t *plant, const paapi_decision_config_t *cfg)
{
    paapi_decision_config_t def;
    float deficit = target - moisture;
    float gain, ms, hi;

    cfg = resolve_cfg(cfg, &def);
    if (!(deficit > 0.0f)) {
        return 0;
    }
    gain = (gain_pct_per_sec > 0.0f) ? gain_pct_per_sec : cfg->default_gain_pct_per_sec;
    if (!(gain > 0.0f)) {
        gain = 1.0f; /* phòng cấu hình hỏng */
    }
    ms = deficit / gain * 1000.0f;
    hi = (float)(plant->max_pump_duration_ms > cfg->min_pump_ms ? plant->max_pump_duration_ms : cfg->min_pump_ms);
    ms = paapi_clampf(ms, (float)cfg->min_pump_ms, hi);
    return (uint32_t)(ms + 0.5f);
}

bool paapi_can_safely_wait_for_rain(float moisture, const paapi_plant_profile_t *plant,
                                    const paapi_weather_t *weather, float drying_rate_pct_per_hour,
                                    const paapi_decision_config_t *cfg)
{
    paapi_decision_config_t def;
    cfg = resolve_cfg(cfg, &def);

    if (weather == NULL || !weather->valid || !plant->rain_exposed) {
        return false;
    }
    if (!(weather->rain_probability >= cfg->rain_probability_min)) {
        return false;
    }
    if (!(weather->expected_rain_mm >= cfg->rain_min_useful_mm)) {
        return false;
    }
    if (!(weather->hours_until_rain >= 0.0f && weather->hours_until_rain <= cfg->max_rain_wait_hours)) {
        return false;
    }
    if (drying_rate_pct_per_hour > 0.0f) {
        /* Số giờ còn lại trước khi chạm ngưỡng nguy cấp phải dài hơn thời gian chờ mưa */
        float hours_to_critical = (moisture - plant->critical_moisture) / drying_rate_pct_per_hour;
        if (!(weather->hours_until_rain < hours_to_critical)) {
            return false;
        }
    }
    return true;
}

static paapi_decision_t make_decision(paapi_action_t action, paapi_reason_t reason, float m, float threshold,
                                      float target, float predicted, uint32_t pump_ms)
{
    paapi_decision_t d;
    d.action = action;
    d.reason = reason;
    d.moisture = m;
    d.threshold = threshold;
    d.target = target;
    d.predicted = predicted;
    d.pump_duration_ms = pump_ms;
    return d;
}

paapi_decision_t paapi_decide_irrigation(const paapi_plant_profile_t *plant, const paapi_sensor_t *sensor,
                                         const paapi_weather_t *weather, const paapi_history_t *history,
                                         const paapi_decision_config_t *cfg)
{
    paapi_decision_config_t def;
    paapi_history_t empty_history;
    const float target = plant->target_moisture;
    float m, pred, threshold;
    uint32_t since_last, duration;

    cfg = resolve_cfg(cfg, &def);
    if (history == NULL) {
        empty_history.now_ms = 0;
        empty_history.has_watered = false;
        empty_history.last_watering_end_ms = 0;
        empty_history.irrigation_gain_pct_per_sec = 0.0f;
        empty_history.prediction_valid = false;
        empty_history.predicted_moisture_pct = NAN;
        empty_history.drying_rate_pct_per_hour = 0.0f;
        empty_history.pump_on_today_ms = 0;
        empty_history.consecutive_no_response = 0;
        history = &empty_history;
    }

    m = (sensor != NULL) ? sensor->soil_moisture_pct : NAN;
    pred = history->prediction_valid ? history->predicted_moisture_pct : NAN;
    since_last = history->has_watered ? (uint32_t)(history->now_ms - history->last_watering_end_ms) : UINT32_MAX;

    /* 1. Điều kiện dừng an toàn (lớp an toàn thứ nhất) */
    if (sensor == NULL || !sensor->soil_valid || isnan(m) || m < cfg->sensor_min_valid_pct ||
        m > cfg->sensor_max_valid_pct) {
        return make_decision(PAAPI_ACTION_STOP_AND_ALERT, PAAPI_REASON_SENSOR_INVALID, m, NAN, target, pred, 0);
    }
    if (history->pump_on_today_ms >= cfg->max_pump_per_day_ms) {
        return make_decision(PAAPI_ACTION_STOP_AND_ALERT, PAAPI_REASON_DAILY_PUMP_LIMIT, m, NAN, target, pred, 0);
    }
    if (history->consecutive_no_response >= cfg->max_no_response) {
        return make_decision(PAAPI_ACTION_STOP_AND_ALERT, PAAPI_REASON_NO_MOISTURE_RESPONSE, m, NAN, target, pred,
                             0);
    }

    threshold = paapi_effective_threshold(plant, sensor, cfg);

    /* 2. Đất đã ≥ max: bơm thêm là nguy cơ úng nên không bao giờ tưới */
    if (m >= plant->max_moisture) {
        return make_decision(PAAPI_ACTION_MONITOR, PAAPI_REASON_ABOVE_MAX, m, threshold, target, pred, 0);
    }

    /* 3. Nguy cấp: bỏ qua khoảng nghỉ, nhưng đất khô kiệt thường thấm kém nên
     *    chỉ bơm nhịp ngắn và vẫn phải chờ thấm giữa các nhịp. */
    if (m <= plant->critical_moisture) {
        uint32_t cap, full;
        if (since_last < plant->soaking_duration_ms) {
            return make_decision(PAAPI_ACTION_WAIT, PAAPI_REASON_CRITICAL_SOAKING, m, threshold, target, pred, 0);
        }
        cap = (uint32_t)((float)plant->max_pump_duration_ms * cfg->critical_pulse_fraction + 0.5f);
        if (cap < cfg->min_pump_ms) {
            cap = cfg->min_pump_ms;
        }
        full = paapi_compute_pump_duration_ms(m, target, history->irrigation_gain_pct_per_sec, plant, cfg);
        return make_decision(PAAPI_ACTION_WATER_LIMITED, PAAPI_REASON_CRITICAL, m, threshold, target, pred,
                             full < cap ? full : cap);
    }

    /* 4. Chưa cần tưới (trừ khi dự báo sắp xuống dưới ngưỡng) */
    if (m > threshold && !(!isnan(pred) && pred <= threshold)) {
        return make_decision(PAAPI_ACTION_MONITOR, PAAPI_REASON_ABOVE_THRESHOLD, m, threshold, target, pred, 0);
    }

    /* 5. Khoảng nghỉ tối thiểu giữa hai chu kỳ */
    if (since_last < plant->min_watering_interval_ms) {
        return make_decision(PAAPI_ACTION_WAIT, PAAPI_REASON_INTERVAL_NOT_REACHED, m, threshold, target, pred, 0);
    }

    /* 6. Hoãn tưới chờ mưa */
    if (paapi_can_safely_wait_for_rain(m, plant, weather, history->drying_rate_pct_per_hour, cfg)) {
        return make_decision(PAAPI_ACTION_RAIN_DELAY, PAAPI_REASON_RAIN_EXPECTED, m, threshold, target, pred, 0);
    }

    /* 7. Tưới theo phản hồi K_i */
    duration = paapi_compute_pump_duration_ms(m, target, history->irrigation_gain_pct_per_sec, plant, cfg);
    if (duration == 0) {
        return make_decision(PAAPI_ACTION_MONITOR, PAAPI_REASON_TARGET_REACHED, m, threshold, target, pred, 0);
    }
    return make_decision(PAAPI_ACTION_WATER,
                         (m <= threshold) ? PAAPI_REASON_BELOW_THRESHOLD : PAAPI_REASON_PREDICTED_BELOW_THRESHOLD,
                         m, threshold, target, pred, duration);
}
