/*
 * plant_profiles.h – Hồ sơ cây dựng sẵn và hồ sơ theo giai đoạn sinh trưởng.
 *
 * LƯU Ý: mọi ngưỡng ở đây là bộ tham số GIẢ ĐỊNH để thử nghiệm thuật toán,
 * không phải ngưỡng chuẩn nông học. Cần hiệu chuẩn theo loại đất, thể tích chậu,
 * vị trí cảm biến và giai đoạn sinh trưởng.
 */
#ifndef PAAPI_PLANT_PROFILES_H
#define PAAPI_PLANT_PROFILES_H

#include "paapi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Trả mảng hồ sơ dựng sẵn; ghi số phần tử vào *count (nếu count != NULL). */
const paapi_plant_profile_t *paapi_builtin_profiles(uint8_t *count);

/* Tìm hồ sơ dựng sẵn theo id. NULL nếu không có (hoặc id == NULL). */
const paapi_plant_profile_t *paapi_find_builtin_profile(const char *id);

/* Tìm thông số giai đoạn s của loài plant_id. NULL nếu loài không có bảng giai đoạn
 * hoặc không có dòng cho s. */
const paapi_growth_stage_profile_t *paapi_find_growth_stage(const char *plant_id, paapi_growth_stage_t s);

/* Tạo hồ sơ hiệu lực = hồ sơ gốc áp giai đoạn s.
 * Không có bảng / s == DEFAULT → bản sao nguyên vẹn.
 * Có → thay min/target, Kc = Kc_gốc × water_factor, giữ critical/max,
 * sau đó ép bất biến critical < min và target < max. */
paapi_plant_profile_t paapi_apply_growth_stage(const paapi_plant_profile_t *base, paapi_growth_stage_t s);

/* true nếu hồ sơ hợp lệ: chuỗi kết thúc '\0' trong mảng,
 * 0 <= critical < min < target < max <= 100, max_pump > 0, soaking > 0, pulses > 0, Kc > 0.
 * Dùng để loại dữ liệu NVS hỏng. */
bool paapi_validate_profile(const paapi_plant_profile_t *p);

#ifdef __cplusplus
}
#endif

#endif /* PAAPI_PLANT_PROFILES_H */
