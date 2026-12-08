/*
 * paapi.js – Bản JavaScript của các phần lõi PAAPI cần để diễn giải dữ liệu thô:
 *   hồ sơ cây, giai đoạn sinh trưởng, ADC → %, ngưỡng hiệu lực, thời gian bơm,
 *   tốc độ khô và phân loại trạng thái cây.
 *
 * Nguồn gốc: firmware/components/paapi (plant_profiles.c, moisture_math.c,
 * irrigation_decision.c). Khi sửa ngưỡng/công thức ở C, phải sửa ở đây cho khớp.
 *
 * LƯU Ý: mọi ngưỡng cây là bộ tham số GIẢ ĐỊNH để thử nghiệm thuật toán, KHÔNG phải
 * ngưỡng độ ẩm chuẩn nông học. Cần hiệu chuẩn theo đất, chậu, vị trí cảm biến.
 *
 * Không phụ thuộc DOM: chạy được trong trình duyệt (global PAAPI) và Node (module.exports)
 * để test bằng `node --test web/test`.
 */
(function (root) {
  'use strict';

  const HOUR_MS = 3600000;
  const MINUTE_MS = 60000;

  /* Hồ sơ dựng sẵn – sao từ plant_profiles.c (giả định thử nghiệm). */
  const PROFILES = [
    { id: 'cactus', name: 'Xương rồng', critical: 5, min: 15, target: 40, max: 60, kc: 0.30,
      minIntervalMs: 48 * HOUR_MS, maxPumpMs: 4000, soakMs: 3 * MINUTE_MS, maxPulses: 2, rainExposed: false },
    { id: 'snake_plant', name: 'Lưỡi hổ', critical: 10, min: 20, target: 45, max: 65, kc: 0.30,
      minIntervalMs: 24 * HOUR_MS, maxPumpMs: 4000, soakMs: 3 * MINUTE_MS, maxPulses: 2, rainExposed: false },
    { id: 'tomato', name: 'Cà chua', critical: 25, min: 45, target: 70, max: 85, kc: 1.15,
      minIntervalMs: 4 * HOUR_MS, maxPumpMs: 5000, soakMs: 2 * MINUTE_MS, maxPulses: 3, rainExposed: true },
    { id: 'lettuce', name: 'Xà lách', critical: 30, min: 50, target: 75, max: 90, kc: 1.00,
      minIntervalMs: 3 * HOUR_MS, maxPumpMs: 5000, soakMs: 2 * MINUTE_MS, maxPulses: 3, rainExposed: true },
    { id: 'basil', name: 'Húng quế', critical: 25, min: 45, target: 70, max: 85, kc: 1.00,
      minIntervalMs: 4 * HOUR_MS, maxPumpMs: 5000, soakMs: 2 * MINUTE_MS, maxPulses: 3, rainExposed: true },
  ];

  /* Chuỗi giai đoạn trùng paapi_stage_str. */
  const STAGES = [
    { id: 'default', name: 'Mặc định' },
    { id: 'seedling', name: 'Cây con' },
    { id: 'vegetative', name: 'Phát triển thân lá' },
    { id: 'flowering', name: 'Ra hoa' },
    { id: 'fruiting', name: 'Nuôi quả' },
    { id: 'late_season', name: 'Cuối vụ' },
  ];

  /* Bảng giai đoạn – sao từ k_tomato_stages (giả định thử nghiệm). */
  const STAGE_TABLES = {
    tomato: {
      seedling: { min: 40, target: 60, waterFactor: 0.7 },
      vegetative: { min: 45, target: 65, waterFactor: 1.0 },
      flowering: { min: 50, target: 70, waterFactor: 1.2 },
      fruiting: { min: 50, target: 75, waterFactor: 1.3 },
      late_season: { min: 40, target: 65, waterFactor: 0.9 },
    },
  };

  /* Cấu hình mặc định – trùng paapi_decision_config_default. */
  const DECISION_CFG = {
    minPumpMs: 1000,
    thresholdTargetGapPct: 5,
    criticalPulseFraction: 0.5,
    defaultGainPctPerSec: 1.0,
  };

  function clamp(v, lo, hi) {
    return v < lo ? lo : v > hi ? hi : v;
  }

  function findProfile(id) {
    return PROFILES.find((p) => p.id === id) || null;
  }

  function stagesFor(plantId) {
    const table = STAGE_TABLES[plantId];
    return STAGES.filter((s) => s.id === 'default' || (table && table[s.id]));
  }

  /* paapi_apply_growth_stage: thay min/target, Kc × water_factor, ép critical < min, target < max. */
  function applyGrowthStage(base, stageId) {
    const out = Object.assign({}, base);
    const g = STAGE_TABLES[base.id] && STAGE_TABLES[base.id][stageId];
    if (!g) return out;
    out.min = g.min;
    out.target = g.target;
    out.kc = base.kc * g.waterFactor;
    if (out.target >= out.max) out.target = out.max - 1;
    if (out.min <= out.critical) out.min = out.critical + 1;
    return out;
  }

  /* paapi_adc_to_moisture_pct: 100·(dry−raw)/(dry−wet), kẹp 0..100; dry == wet → 0. */
  function adcToMoisturePct(raw, dryRaw, wetRaw) {
    if (dryRaw === wetRaw) return 0;
    return clamp((100 * (dryRaw - raw)) / (dryRaw - wetRaw), 0, 100);
  }

  /* Ánh sáng tương đối 0..100 % (chưa hiệu chuẩn lux). invert = ADC tăng khi tối. */
  function lightPct(raw, invert) {
    const pct = (100 * raw) / 4095;
    return clamp(invert ? 100 - pct : pct, 0, 100);
  }

  /* paapi_effective_threshold khi KHÔNG có cảm biến không khí/lux:
   * min kẹp vào [critical, max(critical, target − gap)]. */
  function effectiveThreshold(plant, cfg) {
    const c = cfg || DECISION_CFG;
    const upper = Math.max(plant.critical, plant.target - c.thresholdTargetGapPct);
    return clamp(plant.min, plant.critical, upper);
  }

  /* paapi_compute_pump_duration_ms: deficit/gain·1000 kẹp [minPump, max(minPump, maxPump)]; 0 nếu đủ. */
  function pumpDurationMs(moisture, target, gainPctPerSec, plant, cfg) {
    const c = cfg || DECISION_CFG;
    const deficit = target - moisture;
    if (!(deficit > 0)) return 0;
    const gain = gainPctPerSec > 0 ? gainPctPerSec : c.defaultGainPctPerSec;
    const hi = Math.max(plant.maxPumpMs, c.minPumpMs);
    return Math.round(clamp((deficit / gain) * 1000, c.minPumpMs, hi));
  }

  /* Bộ lọc EMA – trùng paapi_ema_update. */
  function createEma(alpha) {
    return {
      alpha: clamp(alpha, 0, 1),
      value: NaN,
      initialized: false,
      update(x) {
        if (!this.initialized) {
          this.value = x;
          this.initialized = true;
        } else {
          this.value = this.alpha * x + (1 - this.alpha) * this.value;
        }
        return this.value;
      },
      reset() {
        this.initialized = false;
        this.value = NaN;
      },
    };
  }

  /* Tốc độ khô (%/giờ, > 0 = đang khô) bằng hồi quy tuyến tính trên các mẫu
   * {tMs, pct} trong cửa sổ windowMs gần nhất. Cần ≥ minSamples mẫu và trải ≥ minSpanMs,
   * ngược lại trả NaN (chưa đủ dữ liệu). */
  function dryingRatePctPerHour(samples, nowMs, windowMs, minSpanMs, minSamples) {
    const pts = samples.filter((s) => nowMs - s.tMs <= windowMs);
    if (pts.length < (minSamples || 5)) return NaN;
    const span = pts[pts.length - 1].tMs - pts[0].tMs;
    if (span < (minSpanMs || 0)) return NaN;
    const t0 = pts[0].tMs;
    let sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (const p of pts) {
      const x = (p.tMs - t0) / HOUR_MS;
      sx += x; sy += p.pct; sxx += x * x; sxy += x * p.pct;
    }
    const n = pts.length;
    const den = n * sxx - sx * sx;
    if (den === 0) return NaN;
    const slope = (n * sxy - sx * sy) / den; /* %/giờ, âm = đang khô */
    return -slope;
  }

  /* Phân loại trạng thái cây cho giao diện. Thứ tự ưu tiên giống paapi_decide_irrigation
   * (an toàn trước), cộng thêm trạng thái kết nối.
   * in: { connected, deviceOnline, ageMs, staleMs, soilRaw, rawMin, rawMax,
   *       moisturePct, plant (hồ sơ hiệu lực), ratePctPerHour, horizonHours, moistTolerancePct } */
  function classify(i) {
    const plant = i.plant;
    const threshold = effectiveThreshold(plant);
    const base = { threshold, target: plant.target, predicted: NaN, hoursToThreshold: NaN, pumpMs: 0 };

    if (!i.connected) {
      return Object.assign(base, { code: 'NO_BROKER', level: 'offline', title: 'Chưa kết nối broker',
        detail: 'Kiểm tra địa chỉ broker trong Cài đặt.' });
    }
    if (i.deviceOnline === false) {
      return Object.assign(base, { code: 'DEVICE_OFFLINE', level: 'offline', title: 'Thiết bị offline',
        detail: 'ESP32 đã mất kết nối MQTT (LWT).' });
    }
    if (i.ageMs === null || i.ageMs === undefined) {
      return Object.assign(base, { code: 'WAITING', level: 'offline', title: 'Đang chờ dữ liệu',
        detail: 'Chưa nhận được mẫu nào từ thiết bị.' });
    }
    if (i.ageMs > i.staleMs) {
      return Object.assign(base, { code: 'STALE', level: 'offline', title: 'Mất tín hiệu',
        detail: 'Không có dữ liệu mới trong ' + Math.round(i.ageMs / 1000) + ' s.' });
    }
    if (!(i.soilRaw > i.rawMin && i.soilRaw < i.rawMax)) {
      return Object.assign(base, { code: 'SENSOR_INVALID', level: 'danger', title: 'Cảm biến độ ẩm lỗi',
        detail: 'ADC = ' + i.soilRaw + ' nằm ngoài (' + i.rawMin + ', ' + i.rawMax + '): kiểm tra dây/nguồn cảm biến. Không nên tưới.' });
    }

    const m = i.moisturePct;
    const rate = i.ratePctPerHour;
    if (rate > 0) {
      base.predicted = m - rate * i.horizonHours;
      base.hoursToThreshold = m > threshold ? (m - threshold) / rate : 0;
    }

    if (m >= plant.max) {
      return Object.assign(base, { code: 'WATERLOGGED', level: 'warn', title: 'Quá ẩm – nguy cơ úng',
        detail: 'Độ ẩm ≥ ' + plant.max + ' %. Không tưới; kiểm tra thoát nước.' });
    }
    if (m <= plant.critical) {
      const full = pumpDurationMs(m, plant.target, 0, plant);
      const cap = Math.max(Math.round(plant.maxPumpMs * DECISION_CFG.criticalPulseFraction), DECISION_CFG.minPumpMs);
      base.pumpMs = Math.min(full, cap);
      return Object.assign(base, { code: 'CRITICAL', level: 'danger', title: 'Thiếu nước nghiêm trọng',
        detail: 'Độ ẩm ≤ ' + plant.critical + ' %. Tưới nhịp ngắn ~' + (base.pumpMs / 1000).toFixed(1) +
          ' s rồi chờ thấm ' + Math.round(plant.soakMs / 60000) + ' phút.' });
    }
    if (m <= threshold) {
      base.pumpMs = pumpDurationMs(m, plant.target, 0, plant);
      return Object.assign(base, { code: 'NEEDS_WATER', level: 'warn', title: 'Cần tưới',
        detail: 'Dưới ngưỡng ' + threshold.toFixed(0) + ' %. Gợi ý bơm ~' + (base.pumpMs / 1000).toFixed(1) + ' s.' });
    }
    if (!Number.isNaN(base.predicted) && base.predicted <= threshold) {
      return Object.assign(base, { code: 'SOON', level: 'info', title: 'Sắp cần tưới',
        detail: 'Đang khô ' + rate.toFixed(1) + ' %/giờ – chạm ngưỡng sau ~' + formatHours(base.hoursToThreshold) + '.' });
    }
    if (m >= plant.target - (i.moistTolerancePct || 3)) {
      return Object.assign(base, { code: 'MOIST', level: 'ok', title: 'Đủ ẩm',
        detail: 'Đạt mục tiêu ' + plant.target + ' %.' });
    }
    return Object.assign(base, { code: 'OK', level: 'ok', title: 'Bình thường',
      detail: 'Trên ngưỡng tưới ' + threshold.toFixed(0) + ' %.' +
        (rate > 0 ? ' Chạm ngưỡng sau ~' + formatHours(base.hoursToThreshold) + '.' : '') });
  }

  function formatHours(h) {
    if (!Number.isFinite(h)) return '—';
    if (h < 1) return Math.max(1, Math.round(h * 60)) + ' phút';
    if (h < 48) return h.toFixed(1) + ' giờ';
    return (h / 24).toFixed(1) + ' ngày';
  }

  const api = {
    PROFILES, STAGES, STAGE_TABLES, DECISION_CFG,
    clamp, findProfile, stagesFor, applyGrowthStage, adcToMoisturePct, lightPct,
    effectiveThreshold, pumpDurationMs, createEma, dryingRatePctPerHour, classify, formatHours,
  };

  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.PAAPI = api;
})(typeof self !== 'undefined' ? self : this);
