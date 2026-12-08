/*
 * irrigation_controller.h – FSM chu kỳ tưới ngắt quãng + tự học K_i.
 *
 * Không chạm phần cứng: main.c đọc pump_on trong output để bật/tắt relay.
 */
#ifndef PAAPI_IRRIGATION_CONTROLLER_H
#define PAAPI_IRRIGATION_CONTROLLER_H

#include "paapi_types.h"
#include "moisture_predictor.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    paapi_decision_config_t decision;
    uint32_t decision_interval_ms;         /* chu kỳ chạy hàm quyết định khi IDLE */
    uint32_t predictor_sample_interval_ms; /* chu kỳ lấy mẫu cho bộ dự báo */
    uint32_t prediction_horizon_ms;        /* dự báo trước bao lâu */
    float target_tolerance_pct;            /* % – coi như đạt target khi m >= target − tol */
    float min_response_pct;                /* % – mức tăng tối thiểu sau 1 nhịp để coi là có phản hồi */
    float gain_learning_rate;              /* 0..1 – tốc độ học K_i */
    float min_gain_pct_per_sec;            /* %/s – kẹp K_i quan sát */
    float max_gain_pct_per_sec;            /* %/s */
} paapi_controller_config_t;

typedef enum {
    PAAPI_CTRL_IDLE = 0,
    PAAPI_CTRL_PUMPING,
    PAAPI_CTRL_SOAKING,
    PAAPI_CTRL_ALERT
} paapi_ctrl_state_t;

typedef struct {
    bool pump_on;                   /* = state == PUMPING */
    paapi_ctrl_state_t state;
    bool decision_updated;          /* true nếu last_decision vừa thay đổi trong lần update này */
    paapi_decision_t last_decision;
} paapi_ctrl_output_t;

/* Toàn bộ trạng thái controller. Không truy cập trực tiếp từ ngoài – dùng API. */
typedef struct {
    paapi_controller_config_t cfg;
    paapi_plant_profile_t plant;  /* hồ sơ hiệu lực */
    bool has_plant;
    paapi_ctrl_state_t state;

    bool decide_now;              /* quyết định ngay ở lần update kế tiếp */
    uint32_t last_decision_ms;
    paapi_decision_t last_decision;

    paapi_predictor_t predictor;
    uint32_t last_sample_ms;
    float last_sample_moisture_pct;
    bool has_last_sample;

    float learned_gain_pct_per_sec; /* K_i, 0 = chưa học */
    float drying_rate_pct_per_hour; /* r_i lần build_history gần nhất */

    bool has_watered;
    uint32_t last_watering_end_ms;

    bool day_started;
    uint32_t day_start_ms;
    uint32_t pump_on_today_ms;
    uint8_t consecutive_no_response;

    uint8_t pulse_count;
    bool cycle_limited;           /* chu kỳ bắt đầu từ WATER_LIMITED */
    uint32_t pulse_start_ms;
    uint32_t pulse_duration_ms;
    uint32_t soak_end_ms;
    float moisture_before_pct;
} paapi_controller_t;

/* Gán cấu hình mặc định (spec 01 §6.1). */
void paapi_controller_config_default(paapi_controller_config_t *cfg);

/* Khởi tạo controller; cfg NULL → mặc định. Chưa có plant → không bơm. */
void paapi_controller_init(paapi_controller_t *c, const paapi_controller_config_t *cfg);

/* Đặt hồ sơ hiệu lực. Đang PUMPING/SOAKING → huỷ chu kỳ, về IDLE. Quyết định lại ngay.
 * Hồ sơ không hợp lệ (paapi_validate_profile = false) hoặc NULL → bỏ hồ sơ, không bơm. */
void paapi_controller_set_plant(paapi_controller_t *c, const paapi_plant_profile_t *effective);

/* Gọi định kỳ (vd mỗi 50 ms). s/w có thể NULL (coi như không hợp lệ). */
paapi_ctrl_output_t paapi_controller_update(paapi_controller_t *c, uint32_t now_ms,
                                            const paapi_sensor_t *s, const paapi_weather_t *w);

/* Thoát ALERT: đặt IDLE, xoá bộ đếm không phản hồi, quyết định lại ngay. */
void paapi_controller_clear_alert(paapi_controller_t *c);

/* K_i đã học (%/s), 0 = chưa học. */
float paapi_controller_learned_gain(const paapi_controller_t *c);

/* Nạp K_i (vd từ NVS): g <= 0 → 0 (chưa học), còn lại kẹp [min_gain, max_gain]. */
void paapi_controller_set_learned_gain(paapi_controller_t *c, float g);

/* Tốc độ khô r_i (%/giờ) tính ở lần build_history gần nhất; 0 nếu không có. */
float paapi_controller_drying_rate(const paapi_controller_t *c);

/* Dựng paapi_history_t từ trạng thái controller (spec 01 §6.3 build_history). */
paapi_history_t paapi_controller_build_history(paapi_controller_t *c, uint32_t now_ms, const paapi_weather_t *w);

#ifdef __cplusplus
}
#endif

#endif /* PAAPI_IRRIGATION_CONTROLLER_H */
