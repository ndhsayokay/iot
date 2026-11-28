/*
 * paapi_types.c – Chuyển enum ↔ chuỗi.
 */
#include <string.h>

#include "paapi_types.h"

static const char *const k_action_str[] = {
    "STOP_AND_ALERT", "MONITOR", "WAIT", "RAIN_DELAY", "WATER", "WATER_LIMITED",
};

static const char *const k_reason_str[] = {
    "sensor_invalid",
    "daily_pump_limit",
    "no_moisture_response",
    "above_max",
    "above_threshold",
    "target_reached",
    "critical",
    "critical_soaking",
    "below_threshold",
    "predicted_below_threshold",
    "interval_not_reached",
    "rain_expected",
};

static const char *const k_stage_str[PAAPI_STAGE_COUNT] = {
    "default", "seedling", "vegetative", "flowering", "fruiting", "late_season",
};

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

const char *paapi_action_str(paapi_action_t a)
{
    if ((unsigned)a < ARRAY_LEN(k_action_str)) {
        return k_action_str[a];
    }
    return "UNKNOWN";
}

const char *paapi_reason_str(paapi_reason_t r)
{
    if ((unsigned)r < ARRAY_LEN(k_reason_str)) {
        return k_reason_str[r];
    }
    return "unknown";
}

const char *paapi_stage_str(paapi_growth_stage_t s)
{
    if ((unsigned)s < (unsigned)PAAPI_STAGE_COUNT) {
        return k_stage_str[s];
    }
    return "unknown";
}

bool paapi_stage_from_str(const char *str, paapi_growth_stage_t *out)
{
    unsigned i;
    if (str == NULL) {
        return false;
    }
    for (i = 0; i < (unsigned)PAAPI_STAGE_COUNT; i++) {
        if (strcmp(str, k_stage_str[i]) == 0) {
            if (out != NULL) {
                *out = (paapi_growth_stage_t)i;
            }
            return true;
        }
    }
    return false;
}
