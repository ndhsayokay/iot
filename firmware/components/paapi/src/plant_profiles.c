/*
 * plant_profiles.c – Bảng hồ sơ cây dựng sẵn.
 *
 * LƯU Ý: đây là bộ tham số GIẢ ĐỊNH để thử nghiệm thuật toán, KHÔNG phải ngưỡng
 * độ ẩm chuẩn trong nông nghiệp. Cần hiệu chuẩn theo loại đất, thể tích chậu,
 * vị trí cảm biến và giai đoạn sinh trưởng.
 */
#include <string.h>

#include "plant_profiles.h"

#define HOUR_MS 3600000u
#define MINUTE_MS 60000u

static const paapi_plant_profile_t k_profiles[] = {
    {
        .id = "cactus",
        .name = "Xuong rong",
        .critical_moisture = 5.0f,
        .min_moisture = 15.0f,
        .target_moisture = 40.0f,
        .max_moisture = 60.0f,
        .crop_coefficient = 0.30f,
        .min_watering_interval_ms = 48u * HOUR_MS,
        .max_pump_duration_ms = 4000u,
        .soaking_duration_ms = 3u * MINUTE_MS,
        .max_pulses_per_cycle = 2,
        .rain_exposed = false,
        .vpd_low_kpa = 1.0f,
        .vpd_high_kpa = 2.5f,
        .root_depth_mm = 100.0f,
    },
    {
        .id = "snake_plant",
        .name = "Luoi ho",
        .critical_moisture = 10.0f,
        .min_moisture = 20.0f,
        .target_moisture = 45.0f,
        .max_moisture = 65.0f,
        .crop_coefficient = 0.30f,
        .min_watering_interval_ms = 24u * HOUR_MS,
        .max_pump_duration_ms = 4000u,
        .soaking_duration_ms = 3u * MINUTE_MS,
        .max_pulses_per_cycle = 2,
        .rain_exposed = false,
        .vpd_low_kpa = 0.8f,
        .vpd_high_kpa = 2.0f,
        .root_depth_mm = 150.0f,
    },
    {
        .id = "tomato",
        .name = "Ca chua",
        .critical_moisture = 25.0f,
        .min_moisture = 45.0f,
        .target_moisture = 70.0f,
        .max_moisture = 85.0f,
        .crop_coefficient = 1.15f,
        .min_watering_interval_ms = 4u * HOUR_MS,
        .max_pump_duration_ms = 5000u,
        .soaking_duration_ms = 2u * MINUTE_MS,
        .max_pulses_per_cycle = 3,
        .rain_exposed = true,
        .vpd_low_kpa = 0.8f,
        .vpd_high_kpa = 1.2f,
        .root_depth_mm = 300.0f,
    },
    {
        .id = "lettuce",
        .name = "Xa lach",
        .critical_moisture = 30.0f,
        .min_moisture = 50.0f,
        .target_moisture = 75.0f,
        .max_moisture = 90.0f,
        .crop_coefficient = 1.00f,
        .min_watering_interval_ms = 3u * HOUR_MS,
        .max_pump_duration_ms = 5000u,
        .soaking_duration_ms = 2u * MINUTE_MS,
        .max_pulses_per_cycle = 3,
        .rain_exposed = true,
        .vpd_low_kpa = 0.6f,
        .vpd_high_kpa = 1.0f,
        .root_depth_mm = 150.0f,
    },
    {
        .id = "basil",
        .name = "Hung que",
        .critical_moisture = 25.0f,
        .min_moisture = 45.0f,
        .target_moisture = 70.0f,
        .max_moisture = 85.0f,
        .crop_coefficient = 1.00f,
        .min_watering_interval_ms = 4u * HOUR_MS,
        .max_pump_duration_ms = 5000u,
        .soaking_duration_ms = 2u * MINUTE_MS,
        .max_pulses_per_cycle = 3,
        .rain_exposed = true,
        .vpd_low_kpa = 0.8f,
        .vpd_high_kpa = 1.2f,
        .root_depth_mm = 200.0f,
    },
};

#define PROFILE_COUNT ((uint8_t)(sizeof(k_profiles) / sizeof(k_profiles[0])))

/* Giai đoạn sinh trưởng của cà chua (giả định thử nghiệm). */
static const paapi_growth_stage_profile_t k_tomato_stages[] = {
    {PAAPI_STAGE_SEEDLING, 40.0f, 60.0f, 0.7f},
    {PAAPI_STAGE_VEGETATIVE, 45.0f, 65.0f, 1.0f},
    {PAAPI_STAGE_FLOWERING, 50.0f, 70.0f, 1.2f},
    {PAAPI_STAGE_FRUITING, 50.0f, 75.0f, 1.3f},
    {PAAPI_STAGE_LATE_SEASON, 40.0f, 65.0f, 0.9f},
};

typedef struct {
    const char *plant_id;
    const paapi_growth_stage_profile_t *stages;
    uint8_t count;
} stage_table_t;

static const stage_table_t k_stage_tables[] = {
    {"tomato", k_tomato_stages, (uint8_t)(sizeof(k_tomato_stages) / sizeof(k_tomato_stages[0]))},
};

const paapi_plant_profile_t *paapi_builtin_profiles(uint8_t *count)
{
    if (count != NULL) {
        *count = PROFILE_COUNT;
    }
    return k_profiles;
}

const paapi_plant_profile_t *paapi_find_builtin_profile(const char *id)
{
    uint8_t i;
    if (id == NULL) {
        return NULL;
    }
    for (i = 0; i < PROFILE_COUNT; i++) {
        if (strcmp(k_profiles[i].id, id) == 0) {
            return &k_profiles[i];
        }
    }
    return NULL;
}

const paapi_growth_stage_profile_t *paapi_find_growth_stage(const char *plant_id, paapi_growth_stage_t s)
{
    size_t t;
    uint8_t i;
    if (plant_id == NULL || s == PAAPI_STAGE_DEFAULT) {
        return NULL;
    }
    for (t = 0; t < sizeof(k_stage_tables) / sizeof(k_stage_tables[0]); t++) {
        if (strncmp(k_stage_tables[t].plant_id, plant_id, sizeof(((paapi_plant_profile_t *)0)->id)) != 0) {
            continue;
        }
        for (i = 0; i < k_stage_tables[t].count; i++) {
            if (k_stage_tables[t].stages[i].stage == s) {
                return &k_stage_tables[t].stages[i];
            }
        }
    }
    return NULL;
}

paapi_plant_profile_t paapi_apply_growth_stage(const paapi_plant_profile_t *base, paapi_growth_stage_t s)
{
    paapi_plant_profile_t out = *base;
    const paapi_growth_stage_profile_t *g = paapi_find_growth_stage(base->id, s);
    if (g == NULL) {
        return out;
    }
    out.min_moisture = g->min_moisture;
    out.target_moisture = g->target_moisture;
    out.crop_coefficient = base->crop_coefficient * g->water_factor;

    /* Ép bất biến critical < min < target < max */
    if (out.target_moisture >= out.max_moisture) {
        out.target_moisture = out.max_moisture - 1.0f;
    }
    if (out.min_moisture <= out.critical_moisture) {
        out.min_moisture = out.critical_moisture + 1.0f;
    }
    return out;
}

bool paapi_validate_profile(const paapi_plant_profile_t *p)
{
    if (p == NULL) {
        return false;
    }
    if (memchr(p->id, '\0', sizeof p->id) == NULL || memchr(p->name, '\0', sizeof p->name) == NULL) {
        return false;
    }
    /* So sánh viết dạng dương để NAN luôn bị loại */
    if (!(p->critical_moisture >= 0.0f && p->critical_moisture < p->min_moisture &&
          p->min_moisture < p->target_moisture && p->target_moisture < p->max_moisture &&
          p->max_moisture <= 100.0f)) {
        return false;
    }
    if (p->max_pump_duration_ms == 0 || p->soaking_duration_ms == 0 || p->max_pulses_per_cycle == 0) {
        return false;
    }
    if (!(p->crop_coefficient > 0.0f)) {
        return false;
    }
    return true;
}
