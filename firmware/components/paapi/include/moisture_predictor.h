/*
 * moisture_predictor.h – Dự báo độ ẩm bằng hồi quy tuyến tính bình phương tối thiểu
 * trên ring buffer các mẫu (t_ms, moisture).
 */
#ifndef PAAPI_MOISTURE_PREDICTOR_H
#define PAAPI_MOISTURE_PREDICTOR_H

#include "paapi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PAAPI_PREDICTOR_CAPACITY 32

typedef struct {
    uint32_t t_ms[PAAPI_PREDICTOR_CAPACITY];
    float moisture[PAAPI_PREDICTOR_CAPACITY];
    uint8_t count;        /* số mẫu đang có */
    uint8_t head;         /* vị trí ghi kế tiếp */
    uint8_t min_samples;  /* số mẫu tối thiểu để dự báo hợp lệ */
    uint32_t min_span_ms; /* khoảng thời gian tối thiểu giữa mẫu cũ nhất và mới nhất */
} paapi_predictor_t;

/* Khởi tạo và xoá dữ liệu. */
void paapi_predictor_init(paapi_predictor_t *p, uint8_t min_samples, uint32_t min_span_ms);
/* Xoá toàn bộ mẫu, giữ cấu hình. */
void paapi_predictor_reset(paapi_predictor_t *p);
/* Thêm mẫu; đầy thì ghi đè mẫu cũ nhất. */
void paapi_predictor_add(paapi_predictor_t *p, uint32_t t_ms, float moisture_pct);
/* true khi count >= min_samples và span (mới nhất − cũ nhất) >= min_span_ms. */
bool paapi_predictor_valid(const paapi_predictor_t *p);
/* Độ dốc (%/giờ): âm = đang khô; 0 nếu không fit được. */
float paapi_predictor_slope_pct_per_hour(const paapi_predictor_t *p);
/* Độ ẩm dự báo (%) tại at_ms (chịu tràn uint32); NAN nếu không fit được. */
float paapi_predictor_predict_at(const paapi_predictor_t *p, uint32_t at_ms);

#ifdef __cplusplus
}
#endif

#endif /* PAAPI_MOISTURE_PREDICTOR_H */
