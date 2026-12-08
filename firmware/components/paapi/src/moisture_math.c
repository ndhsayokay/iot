/*
 * moisture_math.c – Công thức chuyển đổi, lọc, VPD và FAO-56.
 */
#include <math.h>

#include "moisture_math.h"

float paapi_clampf(float v, float lo, float hi)
{
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

float paapi_adc_to_moisture_pct(int raw, int dry_raw, int wet_raw)
{
    float pct;
    if (dry_raw == wet_raw) {
        return 0.0f;
    }
    /* Chia cho (dry − wet) có dấu nên đúng cả khi dry < wet */
    pct = 100.0f * (float)(dry_raw - raw) / (float)(dry_raw - wet_raw);
    return paapi_clampf(pct, 0.0f, 100.0f);
}

void paapi_ema_init(paapi_ema_t *f, float alpha)
{
    f->alpha = paapi_clampf(alpha, 0.0f, 1.0f);
    f->value = 0.0f;
    f->initialized = false;
}

float paapi_ema_update(paapi_ema_t *f, float x)
{
    if (!f->initialized) {
        f->value = x;
        f->initialized = true;
    } else {
        f->value = f->alpha * x + (1.0f - f->alpha) * f->value;
    }
    return f->value;
}

void paapi_ema_reset(paapi_ema_t *f)
{
    f->value = 0.0f;
    f->initialized = false;
}

float paapi_saturation_vapor_pressure_kpa(float temp_c)
{
    return 0.6108f * expf(17.27f * temp_c / (temp_c + 237.3f));
}

float paapi_vpd_kpa(float temp_c, float rh_pct)
{
    float rh = paapi_clampf(rh_pct, 0.0f, 100.0f);
    return paapi_saturation_vapor_pressure_kpa(temp_c) * (1.0f - rh / 100.0f);
}

float paapi_vpd_threshold_adjustment(float vpd_kpa, const paapi_plant_profile_t *profile,
                                     const paapi_decision_config_t *cfg)
{
    float adj = 0.0f;
    if (vpd_kpa > profile->vpd_high_kpa) {
        adj = cfg->vpd_gain_pct_per_kpa * (vpd_kpa - profile->vpd_high_kpa);
    } else if (vpd_kpa < profile->vpd_low_kpa) {
        adj = -cfg->vpd_gain_pct_per_kpa * (profile->vpd_low_kpa - vpd_kpa);
    }
    return paapi_clampf(adj, -cfg->vpd_max_adjust_pct, cfg->vpd_max_adjust_pct);
}

float paapi_light_threshold_adjustment(float lux, const paapi_decision_config_t *cfg)
{
    return (lux >= cfg->high_light_lux) ? cfg->high_light_adjust_pct : 0.0f;
}

float paapi_crop_et_mm(float et0_mm_per_day, float kc)
{
    if (!(et0_mm_per_day > 0.0f) || !(kc > 0.0f)) {
        return 0.0f;
    }
    return kc * et0_mm_per_day;
}

float paapi_water_deficit_liters(float etc_mm, float effective_rain_mm, float area_m2)
{
    float net = etc_mm - effective_rain_mm;
    if (!(net > 0.0f) || !(area_m2 > 0.0f)) {
        return 0.0f;
    }
    return net * area_m2;
}

float paapi_etc_to_drying_rate_pct_per_hour(float etc_mm_per_day, float root_depth_mm)
{
    if (!(etc_mm_per_day > 0.0f) || !(root_depth_mm > 0.0f)) {
        return 0.0f;
    }
    return etc_mm_per_day / root_depth_mm * 100.0f / 24.0f;
}
