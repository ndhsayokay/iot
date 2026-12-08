/*
 * test_paapi.c – Unit test + mô phỏng chậu cây cho lõi PAAPI.
 * Chạy: cd firmware && make test
 *
 * Mỗi test tương ứng một nhóm tiêu chí nghiệm thu ở spec 01 §7.1 (đánh số T01..T21),
 * cộng một số test bổ sung (TX_*) cho hành vi ngoài bảng nghiệm thu.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "paapi.h"

/* ------------------------------------------------------------------ */
/* Framework test tối giản                                             */
/* ------------------------------------------------------------------ */
static int g_passed = 0;
static int g_failed = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (cond) {                                                              \
            g_passed++;                                                          \
        } else {                                                                 \
            g_failed++;                                                          \
            printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);            \
        }                                                                        \
    } while (0)

#define CHECK_NEAR(actual, expected, eps)                                        \
    do {                                                                         \
        double a_ = (double)(actual), e_ = (double)(expected);                   \
        if (fabs(a_ - e_) <= (double)(eps)) {                                    \
            g_passed++;                                                          \
        } else {                                                                 \
            g_failed++;                                                          \
            printf("    FAIL %s:%d: %s = %.6f, expected %.6f (±%g)\n", __FILE__,  \
                   __LINE__, #actual, a_, e_, (double)(eps));                    \
        }                                                                        \
    } while (0)

#define RUN(fn)                    \
    do {                           \
        printf("[test] %s\n", #fn); \
        fn();                      \
    } while (0)

#define H 3600000u
#define MIN_MS 60000u

/* ------------------------------------------------------------------ */
/* Helper                                                              */
/* ------------------------------------------------------------------ */
static paapi_sensor_t soil(float pct)
{
    paapi_sensor_t s;
    memset(&s, 0, sizeof s);
    s.soil_valid = true;
    s.soil_moisture_pct = pct;
    return s;
}

static paapi_history_t fresh_history(uint32_t now)
{
    paapi_history_t h;
    memset(&h, 0, sizeof h);
    h.now_ms = now;
    h.has_watered = false;
    h.prediction_valid = false;
    h.predicted_moisture_pct = NAN;
    return h;
}

static paapi_weather_t no_weather(void)
{
    paapi_weather_t w;
    memset(&w, 0, sizeof w);
    w.valid = false;
    return w;
}

static const paapi_plant_profile_t *plant(const char *id)
{
    const paapi_plant_profile_t *p = paapi_find_builtin_profile(id);
    if (p == NULL) {
        printf("    FATAL: missing builtin profile %s\n", id);
    }
    return p;
}

typedef struct {
    float moisture;
    float gain_pct_per_sec;
    float dry_pct_per_hour;
    bool responsive;
} SimPot;

static void pot_step(SimPot *pot, uint32_t dt_ms, bool pump_on)
{
    if (pump_on && pot->responsive) {
        pot->moisture += pot->gain_pct_per_sec * (float)dt_ms / 1000.0f;
    }
    pot->moisture -= pot->dry_pct_per_hour * (float)dt_ms / 3.6e6f;
    pot->moisture = paapi_clampf(pot->moisture, 0.0f, 100.0f);
}

typedef struct {
    bool saw_soaking;
    uint32_t pump_total_ms;
    paapi_ctrl_output_t last;
} SimStats;

/* Chạy mô phỏng duration_ms với bước dt = 100 ms. */
static void run_sim(paapi_controller_t *c, SimPot *pot, uint32_t *now, uint32_t duration_ms, SimStats *st)
{
    const uint32_t dt = 100;
    paapi_weather_t w = no_weather();
    uint32_t elapsed;
    for (elapsed = 0; elapsed < duration_ms; elapsed += dt) {
        paapi_sensor_t s = soil(pot->moisture);
        paapi_ctrl_output_t out = paapi_controller_update(c, *now, &s, &w);
        if (out.state == PAAPI_CTRL_SOAKING) {
            st->saw_soaking = true;
        }
        if (out.pump_on) {
            st->pump_total_ms += dt;
        }
        st->last = out;
        pot_step(pot, dt, out.pump_on);
        *now += dt;
    }
}

/* ------------------------------------------------------------------ */
/* Công thức                                                           */
/* ------------------------------------------------------------------ */
static void T01_adc_conversion(void)
{
    CHECK_NEAR(paapi_adc_to_moisture_pct(3000, 3000, 1300), 0.0, 1e-4);
    CHECK_NEAR(paapi_adc_to_moisture_pct(1300, 3000, 1300), 100.0, 1e-4);
    CHECK_NEAR(paapi_adc_to_moisture_pct(2150, 3000, 1300), 50.0, 1e-4);
    CHECK_NEAR(paapi_adc_to_moisture_pct(3500, 3000, 1300), 0.0, 1e-4);
    CHECK_NEAR(paapi_adc_to_moisture_pct(900, 3000, 1300), 100.0, 1e-4);
    /* dry < wet (cảm biến đảo chiều) và dry == wet */
    CHECK_NEAR(paapi_adc_to_moisture_pct(2150, 1300, 3000), 50.0, 1e-4);
    CHECK_NEAR(paapi_adc_to_moisture_pct(3000, 1300, 3000), 100.0, 1e-4);
    CHECK_NEAR(paapi_adc_to_moisture_pct(2000, 2000, 2000), 0.0, 1e-4);
}

static void T02_ema(void)
{
    paapi_ema_t f;
    paapi_ema_init(&f, 0.5f);
    CHECK_NEAR(paapi_ema_update(&f, 40.0f), 40.0, 1e-5);
    CHECK_NEAR(paapi_ema_update(&f, 50.0f), 45.0, 1e-5);
    CHECK_NEAR(paapi_ema_update(&f, 50.0f), 47.5, 1e-5);
    paapi_ema_reset(&f);
    CHECK_NEAR(paapi_ema_update(&f, 10.0f), 10.0, 1e-5);
}

static void T03_vpd(void)
{
    CHECK_NEAR(paapi_saturation_vapor_pressure_kpa(25.0f), 3.168, 0.005);
    CHECK_NEAR(paapi_vpd_kpa(25.0f, 50.0f), 1.584, 0.005);
}

static void T04_fao56(void)
{
    CHECK_NEAR(paapi_crop_et_mm(4.0f, 1.15f), 4.60, 1e-4);
    CHECK_NEAR(paapi_water_deficit_liters(4.60f, 1.0f, 0.10f), 0.36, 1e-4);
    CHECK_NEAR(paapi_water_deficit_liters(4.60f, 10.0f, 0.10f), 0.0, 1e-6);
    CHECK_NEAR(paapi_crop_et_mm(-1.0f, 1.15f), 0.0, 1e-6);
}

/* ------------------------------------------------------------------ */
/* Hồ sơ                                                               */
/* ------------------------------------------------------------------ */
static void T05_builtin_profiles(void)
{
    uint8_t n = 0, i;
    const paapi_plant_profile_t *all = paapi_builtin_profiles(&n);
    CHECK(all != NULL);
    CHECK(n == 5);
    for (i = 0; i < n; i++) {
        CHECK(paapi_validate_profile(&all[i]));
    }
    CHECK(paapi_find_builtin_profile("nope") == NULL);
    CHECK(paapi_find_builtin_profile("tomato") != NULL);
    CHECK(paapi_find_builtin_profile("cactus") != NULL);
    CHECK(paapi_find_builtin_profile("snake_plant") != NULL);
    CHECK(paapi_find_builtin_profile("lettuce") != NULL);
    CHECK(paapi_find_builtin_profile("basil") != NULL);
}

static void T06_growth_stage(void)
{
    const paapi_plant_profile_t *tomato = plant("tomato");
    const paapi_plant_profile_t *cactus = plant("cactus");
    paapi_plant_profile_t eff = paapi_apply_growth_stage(tomato, PAAPI_STAGE_FLOWERING);
    paapi_plant_profile_t c_eff = paapi_apply_growth_stage(cactus, PAAPI_STAGE_FLOWERING);
    paapi_growth_stage_t st = PAAPI_STAGE_DEFAULT;

    CHECK_NEAR(eff.min_moisture, 50.0, 1e-5);
    CHECK_NEAR(eff.target_moisture, 70.0, 1e-5);
    CHECK_NEAR(eff.crop_coefficient, 1.15 * 1.2, 1e-5);
    CHECK_NEAR(eff.critical_moisture, tomato->critical_moisture, 1e-6);
    CHECK_NEAR(eff.max_moisture, tomato->max_moisture, 1e-6);
    CHECK(paapi_validate_profile(&eff));

    CHECK_NEAR(c_eff.min_moisture, 15.0, 1e-5);

    CHECK(paapi_stage_from_str("fruiting", &st));
    CHECK(st == PAAPI_STAGE_FRUITING);
    CHECK(!paapi_stage_from_str("xyz", &st));
    CHECK(st == PAAPI_STAGE_FRUITING);
}

/* ------------------------------------------------------------------ */
/* Hàm quyết định                                                      */
/* ------------------------------------------------------------------ */
static paapi_decision_t decide_simple(const char *id, float m)
{
    paapi_sensor_t s = soil(m);
    paapi_weather_t w = no_weather();
    paapi_history_t h = fresh_history(100u * H);
    return paapi_decide_irrigation(plant(id), &s, &w, &h, NULL);
}

static void T07_same_moisture_different_plants(void)
{
    paapi_decision_t d = decide_simple("tomato", 38.0f);
    CHECK(d.action == PAAPI_ACTION_WATER);
    CHECK(d.reason == PAAPI_REASON_BELOW_THRESHOLD);
    CHECK_NEAR(d.threshold, 45.0, 1e-5);
    CHECK(d.pump_duration_ms > 0);

    CHECK(decide_simple("lettuce", 38.0f).action == PAAPI_ACTION_WATER);
    CHECK(decide_simple("cactus", 38.0f).action == PAAPI_ACTION_MONITOR);
    CHECK(decide_simple("snake_plant", 38.0f).action == PAAPI_ACTION_MONITOR);
}

static void T08_pump_duration(void)
{
    const paapi_plant_profile_t *t = plant("tomato");
    CHECK(t->max_pump_duration_ms == 5000);
    CHECK(paapi_compute_pump_duration_ms(68.0f, 70.0f, 1.0f, t, NULL) == 2000);
    CHECK(paapi_compute_pump_duration_ms(38.0f, 70.0f, 1.0f, t, NULL) == 5000);
    CHECK(paapi_compute_pump_duration_ms(69.8f, 70.0f, 1.0f, t, NULL) == 1000);
    CHECK(paapi_compute_pump_duration_ms(66.0f, 70.0f, 2.0f, t, NULL) == 2000);
    CHECK(paapi_compute_pump_duration_ms(66.0f, 70.0f, 0.0f, t, NULL) == 4000);
    CHECK(paapi_compute_pump_duration_ms(75.0f, 70.0f, 1.0f, t, NULL) == 0);
}

static void T09_sensor_invalid(void)
{
    paapi_sensor_t s = soil(38.0f);
    paapi_weather_t w = no_weather();
    paapi_history_t h = fresh_history(100u * H);
    paapi_decision_t d;

    s.soil_valid = false;
    d = paapi_decide_irrigation(plant("tomato"), &s, &w, &h, NULL);
    CHECK(d.action == PAAPI_ACTION_STOP_AND_ALERT);
    CHECK(d.reason == PAAPI_REASON_SENSOR_INVALID);
    CHECK(isnan(d.threshold));
    CHECK(d.pump_duration_ms == 0);

    s = soil(130.0f);
    d = paapi_decide_irrigation(plant("tomato"), &s, &w, &h, NULL);
    CHECK(d.action == PAAPI_ACTION_STOP_AND_ALERT);
    CHECK(d.reason == PAAPI_REASON_SENSOR_INVALID);

    s = soil(NAN);
    d = paapi_decide_irrigation(plant("tomato"), &s, &w, &h, NULL);
    CHECK(d.action == PAAPI_ACTION_STOP_AND_ALERT);
    CHECK(d.reason == PAAPI_REASON_SENSOR_INVALID);
}

static void T10_safety_limits(void)
{
    paapi_decision_config_t cfg;
    paapi_sensor_t s = soil(38.0f);
    paapi_weather_t w = no_weather();
    paapi_history_t h = fresh_history(100u * H);
    paapi_decision_t d;

    paapi_decision_config_default(&cfg);
    h.pump_on_today_ms = cfg.max_pump_per_day_ms;
    d = paapi_decide_irrigation(plant("tomato"), &s, &w, &h, &cfg);
    CHECK(d.action == PAAPI_ACTION_STOP_AND_ALERT);
    CHECK(d.reason == PAAPI_REASON_DAILY_PUMP_LIMIT);
    CHECK(d.pump_duration_ms == 0);

    h = fresh_history(100u * H);
    h.consecutive_no_response = 3;
    d = paapi_decide_irrigation(plant("tomato"), &s, &w, &h, &cfg);
    CHECK(d.action == PAAPI_ACTION_STOP_AND_ALERT);
    CHECK(d.reason == PAAPI_REASON_NO_MOISTURE_RESPONSE);
}

static void T11_above_max(void)
{
    paapi_decision_t d = decide_simple("tomato", 90.0f);
    CHECK(d.action == PAAPI_ACTION_MONITOR);
    CHECK(d.reason == PAAPI_REASON_ABOVE_MAX);
    CHECK(d.pump_duration_ms == 0);
}

static void T12_watering_interval(void)
{
    paapi_sensor_t s = soil(40.0f);
    paapi_weather_t w = no_weather();
    paapi_history_t h = fresh_history(100u * H);
    paapi_decision_t d;

    h.has_watered = true;
    h.last_watering_end_ms = 99u * H;
    d = paapi_decide_irrigation(plant("tomato"), &s, &w, &h, NULL);
    CHECK(d.action == PAAPI_ACTION_WAIT);
    CHECK(d.reason == PAAPI_REASON_INTERVAL_NOT_REACHED);

    h.last_watering_end_ms = 95u * H;
    d = paapi_decide_irrigation(plant("tomato"), &s, &w, &h, NULL);
    CHECK(d.action == PAAPI_ACTION_WATER);
}

static void T13_critical(void)
{
    paapi_sensor_t s = soil(20.0f);
    paapi_weather_t w = no_weather();
    paapi_history_t h = fresh_history(100u * H);
    paapi_decision_t d;

    h.has_watered = true;
    h.last_watering_end_ms = 100u * H - 1u * MIN_MS;
    d = paapi_decide_irrigation(plant("tomato"), &s, &w, &h, NULL);
    CHECK(d.action == PAAPI_ACTION_WAIT);
    CHECK(d.reason == PAAPI_REASON_CRITICAL_SOAKING);

    h.last_watering_end_ms = 100u * H - 10u * MIN_MS;
    d = paapi_decide_irrigation(plant("tomato"), &s, &w, &h, NULL);
    CHECK(d.action == PAAPI_ACTION_WATER_LIMITED);
    CHECK(d.reason == PAAPI_REASON_CRITICAL);
    CHECK(d.pump_duration_ms == 2500);
}

static void T14_prediction(void)
{
    paapi_sensor_t s = soil(48.0f);
    paapi_weather_t w = no_weather();
    paapi_history_t h = fresh_history(100u * H);
    paapi_decision_t d;

    h.prediction_valid = true;
    h.predicted_moisture_pct = 42.0f;
    d = paapi_decide_irrigation(plant("tomato"), &s, &w, &h, NULL);
    CHECK(d.action == PAAPI_ACTION_WATER);
    CHECK(d.reason == PAAPI_REASON_PREDICTED_BELOW_THRESHOLD);
    CHECK_NEAR(d.predicted, 42.0, 1e-5);

    h.predicted_moisture_pct = 47.0f;
    d = paapi_decide_irrigation(plant("tomato"), &s, &w, &h, NULL);
    CHECK(d.action == PAAPI_ACTION_MONITOR);
    CHECK(d.reason == PAAPI_REASON_ABOVE_THRESHOLD);
}

static void T15_vpd_adjustment(void)
{
    paapi_sensor_t s = soil(47.0f);
    paapi_weather_t w = no_weather();
    paapi_history_t h = fresh_history(100u * H);
    paapi_plant_profile_t mod = *plant("tomato");
    paapi_decision_t d;

    s.air_valid = true;
    s.air_temp_c = 35.0f;
    s.air_humidity_pct = 30.0f;
    CHECK_NEAR(paapi_effective_threshold(plant("tomato"), &s, NULL), 50.0, 1e-4);
    d = paapi_decide_irrigation(plant("tomato"), &s, &w, &h, NULL);
    CHECK_NEAR(d.threshold, 50.0, 1e-4);
    CHECK(d.action == PAAPI_ACTION_WATER);

    mod.min_moisture = 64.0f;
    CHECK(paapi_effective_threshold(&mod, &s, NULL) <= 65.0f + 1e-4f);
}

static void T16_rain_delay(void)
{
    paapi_plant_profile_t t = *plant("tomato");
    paapi_sensor_t s = soil(40.0f);
    paapi_history_t h = fresh_history(100u * H);
    paapi_weather_t w = no_weather();
    paapi_decision_t d;

    w.valid = true;
    w.rain_probability = 0.8f;
    w.expected_rain_mm = 5.0f;
    w.hours_until_rain = 2.0f;
    h.drying_rate_pct_per_hour = 2.0f;
    d = paapi_decide_irrigation(&t, &s, &w, &h, NULL);
    CHECK(d.action == PAAPI_ACTION_RAIN_DELAY);
    CHECK(d.reason == PAAPI_REASON_RAIN_EXPECTED);

    h.drying_rate_pct_per_hour = 10.0f;
    d = paapi_decide_irrigation(&t, &s, &w, &h, NULL);
    CHECK(d.action == PAAPI_ACTION_WATER);

    h.drying_rate_pct_per_hour = 2.0f;
    t.rain_exposed = false;
    d = paapi_decide_irrigation(&t, &s, &w, &h, NULL);
    CHECK(d.action == PAAPI_ACTION_WATER);

    t.rain_exposed = true;
    w.expected_rain_mm = 0.5f;
    d = paapi_decide_irrigation(&t, &s, &w, &h, NULL);
    CHECK(d.action == PAAPI_ACTION_WATER);
}

/* ------------------------------------------------------------------ */
/* Bộ dự báo                                                           */
/* ------------------------------------------------------------------ */
static void fill_predictor(paapi_predictor_t *p, uint32_t t0)
{
    int i;
    for (i = 0; i < 10; i++) {
        paapi_predictor_add(p, t0 + (uint32_t)i * 10u * MIN_MS, 60.0f - 0.5f * (float)i);
    }
}

static void T17_predictor(void)
{
    paapi_predictor_t p;
    const uint32_t t0 = 4000000000u;
    const uint32_t t_last = t0 + 9u * 10u * MIN_MS;

    paapi_predictor_init(&p, 6, 30u * MIN_MS);
    CHECK(!paapi_predictor_valid(&p));
    CHECK(isnan(paapi_predictor_predict_at(&p, t0)));
    fill_predictor(&p, t0);
    CHECK(paapi_predictor_valid(&p));
    CHECK_NEAR(paapi_predictor_slope_pct_per_hour(&p), -3.0, 1e-3);
    CHECK_NEAR(paapi_predictor_predict_at(&p, t_last + 2u * H), 49.5, 0.01);
}

/* Bổ sung: chuỗi mẫu thực sự vượt qua mốc tràn uint32 (2^32 ms). */
static void TX_predictor_wraparound(void)
{
    paapi_predictor_t p;
    const uint32_t t0 = 4294967295u - 30u * MIN_MS; /* mẫu thứ 4 trở đi đã tràn */
    const uint32_t t_last = t0 + 9u * 10u * MIN_MS;

    paapi_predictor_init(&p, 6, 30u * MIN_MS);
    fill_predictor(&p, t0);
    CHECK(t_last < t0); /* xác nhận đã tràn */
    CHECK(paapi_predictor_valid(&p));
    CHECK_NEAR(paapi_predictor_slope_pct_per_hour(&p), -3.0, 1e-3);
    CHECK_NEAR(paapi_predictor_predict_at(&p, t_last + 2u * H), 49.5, 0.01);

    paapi_predictor_reset(&p);
    CHECK(!paapi_predictor_valid(&p));
}

/* ------------------------------------------------------------------ */
/* Controller                                                          */
/* ------------------------------------------------------------------ */
static void T18_controller_full_cycle(void)
{
    static paapi_controller_t c;
    SimPot pot = {38.0f, 3.0f, 1.0f, true};
    SimStats st;
    uint32_t now = 1000;

    memset(&st, 0, sizeof st);
    paapi_controller_init(&c, NULL);
    paapi_controller_set_plant(&c, plant("tomato"));
    run_sim(&c, &pot, &now, 20u * MIN_MS, &st);

    CHECK(st.saw_soaking);
    CHECK(st.last.state == PAAPI_CTRL_IDLE);
    CHECK(!st.last.pump_on);
    CHECK(pot.moisture >= 67.0f && pot.moisture <= 85.0f);
    CHECK_NEAR(paapi_controller_learned_gain(&c), 3.0, 0.3);
    CHECK(st.pump_total_ms <= 3u * 5000u + 200u);
    printf("    moisture=%.2f gain=%.3f pump_total=%lu ms\n", (double)pot.moisture,
           (double)paapi_controller_learned_gain(&c), (unsigned long)st.pump_total_ms);
}

static void T19_controller_no_response(void)
{
    static paapi_controller_t c;
    SimPot pot = {38.0f, 3.0f, 1.0f, false};
    SimStats st;
    uint32_t now = 1000;
    paapi_sensor_t s;
    paapi_weather_t w = no_weather();
    paapi_ctrl_output_t out;

    memset(&st, 0, sizeof st);
    paapi_controller_init(&c, NULL);
    paapi_controller_set_plant(&c, plant("tomato"));
    run_sim(&c, &pot, &now, 30u * MIN_MS, &st);

    CHECK(st.last.state == PAAPI_CTRL_ALERT);
    CHECK(!st.last.pump_on);
    CHECK(st.last.last_decision.action == PAAPI_ACTION_STOP_AND_ALERT);
    CHECK(st.last.last_decision.reason == PAAPI_REASON_NO_MOISTURE_RESPONSE);

    paapi_controller_clear_alert(&c);
    CHECK(c.state == PAAPI_CTRL_IDLE);
    s = soil(pot.moisture);
    out = paapi_controller_update(&c, now, &s, &w);
    CHECK(out.state == PAAPI_CTRL_IDLE);
    CHECK(!out.pump_on);
    CHECK(out.decision_updated);
}

static void T20_controller_sensor_lost_while_pumping(void)
{
    static paapi_controller_t c;
    paapi_sensor_t s = soil(38.0f);
    paapi_weather_t w = no_weather();
    paapi_ctrl_output_t out;

    paapi_controller_init(&c, NULL);
    paapi_controller_set_plant(&c, plant("tomato"));
    out = paapi_controller_update(&c, 1000, &s, &w);
    CHECK(out.pump_on);
    CHECK(out.state == PAAPI_CTRL_PUMPING);

    s.soil_valid = false;
    out = paapi_controller_update(&c, 1500, &s, &w);
    CHECK(!out.pump_on);
    CHECK(out.state == PAAPI_CTRL_ALERT);
    CHECK(out.last_decision.reason == PAAPI_REASON_SENSOR_INVALID);
}

static void T21_controller_cactus_monitor(void)
{
    static paapi_controller_t c;
    paapi_sensor_t s = soil(38.0f);
    paapi_weather_t w = no_weather();
    paapi_ctrl_output_t out;

    paapi_controller_init(&c, NULL);
    paapi_controller_set_plant(&c, plant("cactus"));
    out = paapi_controller_update(&c, 1000, &s, &w);
    CHECK(!out.pump_on);
    CHECK(out.decision_updated);
    CHECK(out.last_decision.action == PAAPI_ACTION_MONITOR);
}

/* Bổ sung: không có hồ sơ, hoặc hồ sơ hỏng → không bơm. */
static void TX_controller_no_or_invalid_plant(void)
{
    static paapi_controller_t c;
    paapi_sensor_t s = soil(10.0f);
    paapi_weather_t w = no_weather();
    paapi_plant_profile_t bad = *plant("tomato");
    paapi_ctrl_output_t out;

    paapi_controller_init(&c, NULL);
    out = paapi_controller_update(&c, 1000, &s, &w);
    CHECK(!out.pump_on);
    CHECK(!out.decision_updated);

    bad.min_moisture = bad.critical_moisture - 1.0f; /* vi phạm critical < min */
    CHECK(!paapi_validate_profile(&bad));
    paapi_controller_set_plant(&c, &bad);
    out = paapi_controller_update(&c, 2000, &s, &w);
    CHECK(!out.pump_on);
}

/* Bổ sung: set_learned_gain kẹp giá trị. */
static void TX_controller_learned_gain_setter(void)
{
    static paapi_controller_t c;
    paapi_controller_init(&c, NULL);
    CHECK_NEAR(paapi_controller_learned_gain(&c), 0.0, 1e-6);
    paapi_controller_set_learned_gain(&c, -1.0f);
    CHECK_NEAR(paapi_controller_learned_gain(&c), 0.0, 1e-6);
    paapi_controller_set_learned_gain(&c, 0.001f);
    CHECK_NEAR(paapi_controller_learned_gain(&c), 0.05, 1e-6);
    paapi_controller_set_learned_gain(&c, 100.0f);
    CHECK_NEAR(paapi_controller_learned_gain(&c), 20.0, 1e-6);
    paapi_controller_set_learned_gain(&c, 2.5f);
    CHECK_NEAR(paapi_controller_learned_gain(&c), 2.5, 1e-6);
}

/* Bổ sung: dự phòng FAO-56 trong build_history khi chưa đủ mẫu cảm biến. */
static void TX_controller_fao56_fallback(void)
{
    static paapi_controller_t c;
    paapi_sensor_t s = soil(80.0f); /* trên ngưỡng → chỉ lấy mẫu, không tưới */
    paapi_weather_t w = no_weather();
    paapi_history_t h;
    float expected_rate;

    paapi_controller_init(&c, NULL);
    paapi_controller_set_plant(&c, plant("tomato"));
    w.valid = true;
    w.et0_mm_per_day = 4.0f;
    (void)paapi_controller_update(&c, 1000, &s, &w);

    h = paapi_controller_build_history(&c, 1000, &w);
    expected_rate = paapi_etc_to_drying_rate_pct_per_hour(paapi_crop_et_mm(4.0f, 1.15f), 300.0f);
    CHECK(h.prediction_valid);
    CHECK_NEAR(h.drying_rate_pct_per_hour, expected_rate, 1e-5);
    CHECK_NEAR(h.predicted_moisture_pct, 80.0f - expected_rate * 2.0f, 1e-4);
    CHECK_NEAR(paapi_controller_drying_rate(&c), expected_rate, 1e-5);

    w.valid = false;
    h = paapi_controller_build_history(&c, 1000, &w);
    CHECK(!h.prediction_valid);
    CHECK(isnan(h.predicted_moisture_pct));
}

static void TX_strings(void)
{
    CHECK(strcmp(paapi_action_str(PAAPI_ACTION_STOP_AND_ALERT), "STOP_AND_ALERT") == 0);
    CHECK(strcmp(paapi_action_str(PAAPI_ACTION_WATER_LIMITED), "WATER_LIMITED") == 0);
    CHECK(strcmp(paapi_reason_str(PAAPI_REASON_BELOW_THRESHOLD), "below_threshold") == 0);
    CHECK(strcmp(paapi_reason_str(PAAPI_REASON_RAIN_EXPECTED), "rain_expected") == 0);
    CHECK(strcmp(paapi_stage_str(PAAPI_STAGE_LATE_SEASON), "late_season") == 0);
    CHECK(strcmp(paapi_stage_str(PAAPI_STAGE_DEFAULT), "default") == 0);
}

int main(void)
{
    RUN(T01_adc_conversion);
    RUN(T02_ema);
    RUN(T03_vpd);
    RUN(T04_fao56);
    RUN(T05_builtin_profiles);
    RUN(T06_growth_stage);
    RUN(T07_same_moisture_different_plants);
    RUN(T08_pump_duration);
    RUN(T09_sensor_invalid);
    RUN(T10_safety_limits);
    RUN(T11_above_max);
    RUN(T12_watering_interval);
    RUN(T13_critical);
    RUN(T14_prediction);
    RUN(T15_vpd_adjustment);
    RUN(T16_rain_delay);
    RUN(T17_predictor);
    RUN(TX_predictor_wraparound);
    RUN(T18_controller_full_cycle);
    RUN(T19_controller_no_response);
    RUN(T20_controller_sensor_lost_while_pumping);
    RUN(T21_controller_cactus_monitor);
    RUN(TX_controller_no_or_invalid_plant);
    RUN(TX_controller_learned_gain_setter);
    RUN(TX_controller_fao56_fallback);
    RUN(TX_strings);

    printf("\n%d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
