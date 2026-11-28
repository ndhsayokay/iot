/*
 * irrigation_controller.c – FSM tưới ngắt quãng + tự học K_i (lớp an toàn thứ hai:
 * giới hạn nhịp/chu kỳ/ngày). Không chạm phần cứng.
 */
#include <math.h>
#include <string.h>

#include "irrigation_controller.h"
#include "irrigation_decision.h"
#include "moisture_math.h"
#include "plant_profiles.h"

#define DAY_MS 86400000u
#define MS_PER_HOUR_F 3.6e6f
#define PREDICTOR_MIN_SAMPLES 6
#define PREDICTOR_MIN_SPAN_MS (30u * 60000u)

void paapi_controller_config_default(paapi_controller_config_t *cfg)
{
    paapi_decision_config_default(&cfg->decision);
    cfg->decision_interval_ms = 60000u;
    cfg->predictor_sample_interval_ms = 300000u;
    cfg->prediction_horizon_ms = 7200000u;
    cfg->target_tolerance_pct = 2.0f;
    cfg->min_response_pct = 1.0f;
    cfg->gain_learning_rate = 0.3f;
    cfg->min_gain_pct_per_sec = 0.05f;
    cfg->max_gain_pct_per_sec = 20.0f;
}

void paapi_controller_init(paapi_controller_t *c, const paapi_controller_config_t *cfg)
{
    memset(c, 0, sizeof *c);
    if (cfg != NULL) {
        c->cfg = *cfg;
    } else {
        paapi_controller_config_default(&c->cfg);
    }
    c->has_plant = false;
    c->state = PAAPI_CTRL_IDLE;
    c->decide_now = true;
    c->last_decision.action = PAAPI_ACTION_MONITOR;
    c->last_decision.reason = PAAPI_REASON_ABOVE_THRESHOLD;
    c->last_decision.moisture = NAN;
    c->last_decision.threshold = NAN;
    c->last_decision.target = NAN;
    c->last_decision.predicted = NAN;
    c->last_decision.pump_duration_ms = 0;
    c->last_sample_moisture_pct = NAN;
    paapi_predictor_init(&c->predictor, PREDICTOR_MIN_SAMPLES, PREDICTOR_MIN_SPAN_MS);
}

void paapi_controller_set_plant(paapi_controller_t *c, const paapi_plant_profile_t *effective)
{
    if (c->state == PAAPI_CTRL_PUMPING || c->state == PAAPI_CTRL_SOAKING) {
        c->state = PAAPI_CTRL_IDLE; /* huỷ chu kỳ đang chạy, bơm tắt */
        c->pulse_count = 0;
    }
    if (effective == NULL || !paapi_validate_profile(effective)) {
        c->has_plant = false;
        return;
    }
    c->plant = *effective;
    c->has_plant = true;
    c->decide_now = true;
}

void paapi_controller_clear_alert(paapi_controller_t *c)
{
    c->state = PAAPI_CTRL_IDLE;
    c->consecutive_no_response = 0;
    c->pulse_count = 0;
    c->decide_now = true;
}

float paapi_controller_learned_gain(const paapi_controller_t *c)
{
    return c->learned_gain_pct_per_sec;
}

void paapi_controller_set_learned_gain(paapi_controller_t *c, float g)
{
    if (!(g > 0.0f)) {
        c->learned_gain_pct_per_sec = 0.0f;
        return;
    }
    c->learned_gain_pct_per_sec = paapi_clampf(g, c->cfg.min_gain_pct_per_sec, c->cfg.max_gain_pct_per_sec);
}

float paapi_controller_drying_rate(const paapi_controller_t *c)
{
    return c->drying_rate_pct_per_hour;
}

paapi_history_t paapi_controller_build_history(paapi_controller_t *c, uint32_t now_ms, const paapi_weather_t *w)
{
    paapi_history_t h;
    h.now_ms = now_ms;
    h.has_watered = c->has_watered;
    h.last_watering_end_ms = c->last_watering_end_ms;
    h.irrigation_gain_pct_per_sec = c->learned_gain_pct_per_sec;
    h.pump_on_today_ms = c->pump_on_today_ms;
    h.consecutive_no_response = c->consecutive_no_response;

    if (paapi_predictor_valid(&c->predictor)) {
        float p = paapi_predictor_predict_at(&c->predictor, now_ms + c->cfg.prediction_horizon_ms);
        h.drying_rate_pct_per_hour = -paapi_predictor_slope_pct_per_hour(&c->predictor);
        h.predicted_moisture_pct = p;
        h.prediction_valid = !isnan(p);
    } else if (w != NULL && w->valid && w->et0_mm_per_day > 0.0f && c->has_last_sample && c->has_plant) {
        /* Dự phòng FAO-56 khi chưa đủ dữ liệu cảm biến; cảm biến vẫn là nguồn kiểm chứng */
        float etc = paapi_crop_et_mm(w->et0_mm_per_day, c->plant.crop_coefficient);
        float rate = paapi_etc_to_drying_rate_pct_per_hour(etc, c->plant.root_depth_mm);
        h.drying_rate_pct_per_hour = rate;
        h.predicted_moisture_pct =
            c->last_sample_moisture_pct - rate * ((float)c->cfg.prediction_horizon_ms / MS_PER_HOUR_F);
        h.prediction_valid = true;
    } else {
        h.drying_rate_pct_per_hour = 0.0f;
        h.predicted_moisture_pct = NAN;
        h.prediction_valid = false;
    }
    c->drying_rate_pct_per_hour = h.drying_rate_pct_per_hour;
    return h;
}

/* ------------------------------------------------------------------ */
/* Nội bộ                                                              */
/* ------------------------------------------------------------------ */
static bool sensor_ok(const paapi_controller_t *c, const paapi_sensor_t *s)
{
    return s != NULL && s->soil_valid && !isnan(s->soil_moisture_pct) &&
           s->soil_moisture_pct >= c->cfg.decision.sensor_min_valid_pct &&
           s->soil_moisture_pct <= c->cfg.decision.sensor_max_valid_pct;
}

static void enter_alert(paapi_controller_t *c, paapi_reason_t reason, float m, paapi_ctrl_output_t *out)
{
    c->state = PAAPI_CTRL_ALERT;
    c->last_decision.action = PAAPI_ACTION_STOP_AND_ALERT;
    c->last_decision.reason = reason;
    c->last_decision.moisture = m;
    c->last_decision.threshold = NAN;
    c->last_decision.target = c->plant.target_moisture;
    c->last_decision.predicted = NAN;
    c->last_decision.pump_duration_ms = 0;
    out->decision_updated = true;
}

static void end_cycle(paapi_controller_t *c, uint32_t now)
{
    c->state = PAAPI_CTRL_IDLE;
    c->has_watered = true;
    c->last_watering_end_ms = now;
    c->last_decision_ms = now;
    c->pulse_count = 0;
    /* Đường khô tự nhiên bị gián đoạn bởi lần tưới → học lại từ đầu */
    paapi_predictor_reset(&c->predictor);
}

static void start_pulse(paapi_controller_t *c, uint32_t now, uint32_t ms, bool limited, float m,
                        paapi_ctrl_output_t *out)
{
    uint32_t budget = (c->pump_on_today_ms < c->cfg.decision.max_pump_per_day_ms)
                          ? c->cfg.decision.max_pump_per_day_ms - c->pump_on_today_ms
                          : 0u;
    if (ms > budget) {
        ms = budget;
    }
    if (ms == 0) {
        if (c->pulse_count > 0) {
            end_cycle(c, now);
        }
        enter_alert(c, PAAPI_REASON_DAILY_PUMP_LIMIT, m, out);
        return;
    }
    c->state = PAAPI_CTRL_PUMPING;
    c->pulse_start_ms = now;
    c->pulse_duration_ms = ms;
    c->moisture_before_pct = m;
    c->pulse_count++;
    c->cycle_limited = limited;
}

static uint32_t limited_cap_ms(const paapi_controller_t *c)
{
    uint32_t cap = (uint32_t)((float)c->plant.max_pump_duration_ms * c->cfg.decision.critical_pulse_fraction + 0.5f);
    return cap < c->cfg.decision.min_pump_ms ? c->cfg.decision.min_pump_ms : cap;
}

static void handle_idle(paapi_controller_t *c, uint32_t now, const paapi_sensor_t *s, const paapi_weather_t *w,
                        paapi_ctrl_output_t *out)
{
    paapi_history_t h;
    paapi_decision_t d;

    if (sensor_ok(c, s) &&
        (c->predictor.count == 0 || (uint32_t)(now - c->last_sample_ms) >= c->cfg.predictor_sample_interval_ms)) {
        paapi_predictor_add(&c->predictor, now, s->soil_moisture_pct);
        c->last_sample_ms = now;
        c->last_sample_moisture_pct = s->soil_moisture_pct;
        c->has_last_sample = true;
    }

    if (!c->decide_now && (uint32_t)(now - c->last_decision_ms) < c->cfg.decision_interval_ms) {
        return;
    }
    c->decide_now = false;
    c->last_decision_ms = now;

    h = paapi_controller_build_history(c, now, w);
    d = paapi_decide_irrigation(&c->plant, s, w, &h, &c->cfg.decision);
    c->last_decision = d;
    out->decision_updated = true;

    if (d.action == PAAPI_ACTION_STOP_AND_ALERT) {
        c->state = PAAPI_CTRL_ALERT;
    } else if (d.action == PAAPI_ACTION_WATER || d.action == PAAPI_ACTION_WATER_LIMITED) {
        c->pulse_count = 0;
        start_pulse(c, now, d.pump_duration_ms, d.action == PAAPI_ACTION_WATER_LIMITED, d.moisture, out);
    }
}

static void handle_pumping(paapi_controller_t *c, uint32_t now, const paapi_sensor_t *s, paapi_ctrl_output_t *out)
{
    uint32_t elapsed = (uint32_t)(now - c->pulse_start_ms);

    if (!sensor_ok(c, s)) {
        /* Mất cảm biến khi đang bơm: dừng ngay, ghi nhận lượng đã bơm */
        c->pump_on_today_ms += (elapsed < c->pulse_duration_ms) ? elapsed : c->pulse_duration_ms;
        end_cycle(c, now);
        enter_alert(c, PAAPI_REASON_SENSOR_INVALID, (s != NULL) ? s->soil_moisture_pct : NAN, out);
        return;
    }
    if (elapsed >= c->pulse_duration_ms) {
        c->pump_on_today_ms += c->pulse_duration_ms;
        c->state = PAAPI_CTRL_SOAKING;
        c->soak_end_ms = now + c->plant.soaking_duration_ms;
    }
}

static void handle_soaking(paapi_controller_t *c, uint32_t now, const paapi_sensor_t *s, paapi_ctrl_output_t *out)
{
    float m, rise, sec;
    uint32_t next_ms;

    if ((int32_t)(now - c->soak_end_ms) < 0) {
        return;
    }
    if (!sensor_ok(c, s)) {
        end_cycle(c, now);
        enter_alert(c, PAAPI_REASON_SENSOR_INVALID, (s != NULL) ? s->soil_moisture_pct : NAN, out);
        return;
    }
    m = s->soil_moisture_pct;

    /* Tự học K_i từ phản hồi của nhịp vừa rồi */
    rise = m - c->moisture_before_pct;
    sec = (float)c->pulse_duration_ms / 1000.0f;
    if (rise < c->cfg.min_response_pct) {
        if (c->consecutive_no_response < UINT8_MAX) {
            c->consecutive_no_response++;
        }
    } else {
        float observed = paapi_clampf(rise / sec, c->cfg.min_gain_pct_per_sec, c->cfg.max_gain_pct_per_sec);
        c->consecutive_no_response = 0;
        if (c->learned_gain_pct_per_sec <= 0.0f) {
            c->learned_gain_pct_per_sec = observed;
        } else {
            c->learned_gain_pct_per_sec = (1.0f - c->cfg.gain_learning_rate) * c->learned_gain_pct_per_sec +
                                          c->cfg.gain_learning_rate * observed;
        }
    }

    if (c->consecutive_no_response >= c->cfg.decision.max_no_response) {
        end_cycle(c, now);
        enter_alert(c, PAAPI_REASON_NO_MOISTURE_RESPONSE, m, out);
        return;
    }

    if (m >= c->plant.target_moisture - c->cfg.target_tolerance_pct || m >= c->plant.max_moisture ||
        c->pulse_count >= c->plant.max_pulses_per_cycle) {
        end_cycle(c, now);
        return;
    }

    next_ms = paapi_compute_pump_duration_ms(m, c->plant.target_moisture, c->learned_gain_pct_per_sec, &c->plant,
                                             &c->cfg.decision);
    if (c->cycle_limited) {
        uint32_t cap = limited_cap_ms(c);
        if (next_ms > cap) {
            next_ms = cap;
        }
    }
    if (next_ms == 0) {
        end_cycle(c, now);
        return;
    }
    start_pulse(c, now, next_ms, c->cycle_limited, m, out);
}

paapi_ctrl_output_t paapi_controller_update(paapi_controller_t *c, uint32_t now_ms, const paapi_sensor_t *s,
                                            const paapi_weather_t *w)
{
    paapi_ctrl_output_t out;
    out.pump_on = false;
    out.decision_updated = false;

    if (!c->has_plant) {
        if (c->state == PAAPI_CTRL_PUMPING || c->state == PAAPI_CTRL_SOAKING) {
            c->state = PAAPI_CTRL_IDLE;
        }
        out.state = c->state;
        out.last_decision = c->last_decision;
        return out;
    }

    /* Bộ đếm thời gian bơm theo ngày */
    if (!c->day_started) {
        c->day_started = true;
        c->day_start_ms = now_ms;
    } else if ((uint32_t)(now_ms - c->day_start_ms) >= DAY_MS) {
        c->day_start_ms = now_ms;
        c->pump_on_today_ms = 0;
    }

    switch (c->state) {
    case PAAPI_CTRL_IDLE:
        handle_idle(c, now_ms, s, w, &out);
        break;
    case PAAPI_CTRL_PUMPING:
        handle_pumping(c, now_ms, s, &out);
        break;
    case PAAPI_CTRL_SOAKING:
        handle_soaking(c, now_ms, s, &out);
        break;
    case PAAPI_CTRL_ALERT:
    default:
        break; /* không bơm cho tới khi clear_alert */
    }

    out.state = c->state;
    out.pump_on = (c->state == PAAPI_CTRL_PUMPING);
    out.last_decision = c->last_decision;
    return out;
}
