/*
 * paapi_types.h – Kiểu dữ liệu dùng chung của lõi PAAPI
 * (Plant-Aware Adaptive Predictive Irrigation).
 *
 * C99 thuần, không phụ thuộc ESP-IDF. Mọi struct chỉ chứa kiểu kích thước cố định
 * (không con trỏ) để có thể lưu thẳng vào NVS bằng nvs_set_blob.
 *
 * Đơn vị: độ ẩm % (0–100), thời gian ms, VPD kPa, ET mm/ngày.
 */
#ifndef PAAPI_TYPES_H
#define PAAPI_TYPES_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* 1.1 Giai đoạn sinh trưởng                                           */
/* ------------------------------------------------------------------ */
typedef enum {
    PAAPI_STAGE_DEFAULT = 0, /* dùng nguyên hồ sơ loài */
    PAAPI_STAGE_SEEDLING,    /* cây con */
    PAAPI_STAGE_VEGETATIVE,  /* phát triển thân lá */
    PAAPI_STAGE_FLOWERING,   /* ra hoa */
    PAAPI_STAGE_FRUITING,    /* nuôi quả */
    PAAPI_STAGE_LATE_SEASON, /* cuối vụ */
    PAAPI_STAGE_COUNT
} paapi_growth_stage_t;

/* ------------------------------------------------------------------ */
/* 1.2 Hồ sơ một loài cây                                              */
/* Các ngưỡng là GIẢ ĐỊNH THỬ NGHIỆM, không phải chuẩn nông học.        */
/* ------------------------------------------------------------------ */
typedef struct {
    char id[16];                       /* mã loài, vd "tomato" */
    char name[32];                     /* tên hiển thị (ASCII) */
    float critical_moisture;           /* % – dưới mức này: thiếu nước nghiêm trọng */
    float min_moisture;                /* % – ngưỡng bắt đầu tưới */
    float target_moisture;             /* % – mục tiêu sau tưới */
    float max_moisture;                /* % – giới hạn trên (úng) */
    float crop_coefficient;            /* Kc FAO-56 (không thứ nguyên) */
    uint32_t min_watering_interval_ms; /* khoảng nghỉ tối thiểu giữa 2 chu kỳ */
    uint32_t max_pump_duration_ms;     /* bơm tối đa cho MỘT nhịp */
    uint32_t soaking_duration_ms;      /* chờ thấm giữa các nhịp */
    uint8_t max_pulses_per_cycle;      /* số nhịp tối đa / chu kỳ */
    bool rain_exposed;                 /* chậu hứng được mưa */
    float vpd_low_kpa;                 /* cận dưới khoảng VPD thích hợp */
    float vpd_high_kpa;                /* cận trên khoảng VPD thích hợp */
    float root_depth_mm;               /* độ sâu vùng rễ */
} paapi_plant_profile_t;

/* ------------------------------------------------------------------ */
/* 1.3 Thông số theo giai đoạn sinh trưởng                             */
/* ------------------------------------------------------------------ */
typedef struct {
    paapi_growth_stage_t stage;
    float min_moisture;    /* % – ngưỡng bắt đầu tưới ở giai đoạn này */
    float target_moisture; /* % – mục tiêu ở giai đoạn này */
    float water_factor;    /* hệ số nhân Kc (nhu cầu nước tương đối) */
} paapi_growth_stage_profile_t;

/* ------------------------------------------------------------------ */
/* 1.4 Đầu vào                                                         */
/* ------------------------------------------------------------------ */
typedef struct {
    bool soil_valid;
    float soil_moisture_pct; /* % – đã lọc EMA */
    bool air_valid;
    float air_temp_c;        /* °C */
    float air_humidity_pct;  /* % RH */
    bool light_valid;
    float light_lux;         /* lux */
} paapi_sensor_t;

typedef struct {
    bool valid;
    float rain_probability; /* 0..1 */
    float expected_rain_mm; /* mm */
    float hours_until_rain; /* giờ */
    float et0_mm_per_day;   /* mm/ngày, <= 0 = không có */
} paapi_weather_t;

typedef struct {
    uint32_t now_ms;
    bool has_watered;
    uint32_t last_watering_end_ms;
    float irrigation_gain_pct_per_sec; /* K_i, 0 = chưa học */
    bool prediction_valid;
    float predicted_moisture_pct;      /* % tại thời điểm dự báo */
    float drying_rate_pct_per_hour;    /* r_i, > 0 = đang khô */
    uint32_t pump_on_today_ms;
    uint8_t consecutive_no_response;
} paapi_history_t;

/* ------------------------------------------------------------------ */
/* 1.5 Cấu hình hàm quyết định                                         */
/* ------------------------------------------------------------------ */
typedef struct {
    uint32_t max_pump_per_day_ms;   /* tổng thời gian bơm tối đa / ngày */
    uint8_t max_no_response;        /* số nhịp liên tiếp không tăng ẩm trước khi báo lỗi */
    uint32_t min_pump_ms;           /* nhịp bơm ngắn nhất */
    float sensor_min_valid_pct;     /* % – dưới mức này coi cảm biến hỏng */
    float sensor_max_valid_pct;     /* % – trên mức này coi cảm biến hỏng */
    float vpd_gain_pct_per_kpa;     /* % ngưỡng thay đổi / kPa lệch khỏi khoảng VPD */
    float vpd_max_adjust_pct;       /* % – biên điều chỉnh VPD tối đa (±) */
    float high_light_lux;           /* lux – ngưỡng ánh sáng mạnh */
    float high_light_adjust_pct;    /* % – cộng vào ngưỡng khi ánh sáng mạnh */
    float threshold_target_gap_pct; /* % – ngưỡng phải thấp hơn target ít nhất bấy nhiêu */
    float critical_pulse_fraction;  /* tỉ lệ max_pump cho nhịp ở mức nguy cấp */
    float rain_probability_min;     /* 0..1 – xác suất mưa tối thiểu để hoãn tưới */
    float rain_min_useful_mm;       /* mm – lượng mưa tối thiểu có ích */
    float max_rain_wait_hours;      /* giờ – chờ mưa tối đa */
    float default_gain_pct_per_sec; /* %/s – K_i mặc định khi chưa học */
} paapi_decision_config_t;

/* ------------------------------------------------------------------ */
/* 1.6 Đầu ra                                                          */
/* ------------------------------------------------------------------ */
typedef enum {
    PAAPI_ACTION_STOP_AND_ALERT = 0,
    PAAPI_ACTION_MONITOR,
    PAAPI_ACTION_WAIT,
    PAAPI_ACTION_RAIN_DELAY,
    PAAPI_ACTION_WATER,
    PAAPI_ACTION_WATER_LIMITED
} paapi_action_t;

typedef enum {
    PAAPI_REASON_SENSOR_INVALID = 0,
    PAAPI_REASON_DAILY_PUMP_LIMIT,
    PAAPI_REASON_NO_MOISTURE_RESPONSE,
    PAAPI_REASON_ABOVE_MAX,
    PAAPI_REASON_ABOVE_THRESHOLD,
    PAAPI_REASON_TARGET_REACHED,
    PAAPI_REASON_CRITICAL,
    PAAPI_REASON_CRITICAL_SOAKING,
    PAAPI_REASON_BELOW_THRESHOLD,
    PAAPI_REASON_PREDICTED_BELOW_THRESHOLD,
    PAAPI_REASON_INTERVAL_NOT_REACHED,
    PAAPI_REASON_RAIN_EXPECTED
} paapi_reason_t;

typedef struct {
    paapi_action_t action;
    paapi_reason_t reason;
    float moisture;          /* % – độ ẩm dùng để quyết định */
    float threshold;         /* % – ngưỡng hiệu lực; NAN khi dừng vì an toàn */
    float target;            /* % – độ ẩm mục tiêu */
    float predicted;         /* % – độ ẩm dự báo; NAN nếu không có */
    uint32_t pump_duration_ms; /* > 0 chỉ khi WATER / WATER_LIMITED */
} paapi_decision_t;

/* Chuỗi hằng của action: "STOP_AND_ALERT", "MONITOR", ... ("UNKNOWN" nếu ngoài miền). */
const char *paapi_action_str(paapi_action_t a);

/* Chuỗi snake_case của reason: "below_threshold", ... ("unknown" nếu ngoài miền). */
const char *paapi_reason_str(paapi_reason_t r);

/* Chuỗi của stage: "default", "seedling", ... ("unknown" nếu ngoài miền). */
const char *paapi_stage_str(paapi_growth_stage_t s);

/* Phân tích chuỗi stage. Trả true và ghi *out nếu khớp; false nếu không (giữ nguyên *out). */
bool paapi_stage_from_str(const char *str, paapi_growth_stage_t *out);

#ifdef __cplusplus
}
#endif

#endif /* PAAPI_TYPES_H */
