/*
 * moisture_predictor.c – Hồi quy tuyến tính trên ring buffer.
 *
 * Trục x = số giờ so với mẫu mới nhất (≤ 0), tính bằng phép trừ không dấu
 * (uint32_t)(t_newest − t_i) để chịu tràn millis. Tổng tính bằng double.
 */
#include <math.h>
#include <string.h>

#include "moisture_predictor.h"

#define MS_PER_HOUR 3.6e6

void paapi_predictor_init(paapi_predictor_t *p, uint8_t min_samples, uint32_t min_span_ms)
{
    memset(p, 0, sizeof *p);
    p->min_samples = min_samples;
    p->min_span_ms = min_span_ms;
}

void paapi_predictor_reset(paapi_predictor_t *p)
{
    p->count = 0;
    p->head = 0;
}

void paapi_predictor_add(paapi_predictor_t *p, uint32_t t_ms, float moisture_pct)
{
    p->t_ms[p->head] = t_ms;
    p->moisture[p->head] = moisture_pct;
    p->head = (uint8_t)((p->head + 1u) % PAAPI_PREDICTOR_CAPACITY);
    if (p->count < PAAPI_PREDICTOR_CAPACITY) {
        p->count++;
    }
}

static uint8_t newest_index(const paapi_predictor_t *p)
{
    return (uint8_t)((p->head + PAAPI_PREDICTOR_CAPACITY - 1u) % PAAPI_PREDICTOR_CAPACITY);
}

static uint8_t oldest_index(const paapi_predictor_t *p)
{
    return (uint8_t)((p->head + PAAPI_PREDICTOR_CAPACITY - p->count) % PAAPI_PREDICTOR_CAPACITY);
}

bool paapi_predictor_valid(const paapi_predictor_t *p)
{
    uint32_t span;
    if (p->count == 0 || p->count < p->min_samples) {
        return false;
    }
    span = (uint32_t)(p->t_ms[newest_index(p)] - p->t_ms[oldest_index(p)]);
    return span >= p->min_span_ms;
}

/* Fit y = intercept + slope·x (x giờ, ≤ 0). Trả false nếu không fit được. */
static bool fit(const paapi_predictor_t *p, double *slope, double *intercept)
{
    double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0, n, denom;
    uint32_t t_newest;
    uint8_t k;

    if (p->count < 2) {
        return false;
    }
    t_newest = p->t_ms[newest_index(p)];
    for (k = 0; k < p->count; k++) {
        uint8_t i = (uint8_t)((oldest_index(p) + k) % PAAPI_PREDICTOR_CAPACITY);
        double x = -(double)(uint32_t)(t_newest - p->t_ms[i]) / MS_PER_HOUR;
        double y = (double)p->moisture[i];
        sx += x;
        sy += y;
        sxx += x * x;
        sxy += x * y;
    }
    n = (double)p->count;
    denom = n * sxx - sx * sx;
    if (fabs(denom) < 1e-12) {
        return false;
    }
    *slope = (n * sxy - sx * sy) / denom;
    *intercept = (sy - *slope * sx) / n;
    return true;
}

float paapi_predictor_slope_pct_per_hour(const paapi_predictor_t *p)
{
    double slope, intercept;
    if (!fit(p, &slope, &intercept)) {
        return 0.0f;
    }
    return (float)slope;
}

float paapi_predictor_predict_at(const paapi_predictor_t *p, uint32_t at_ms)
{
    double slope, intercept, hours_ahead;
    if (!fit(p, &slope, &intercept)) {
        return NAN;
    }
    hours_ahead = (double)(int32_t)(at_ms - p->t_ms[newest_index(p)]) / MS_PER_HOUR;
    return (float)(intercept + slope * hours_ahead);
}
