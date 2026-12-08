/* Test logic web – chạy: node --test web/test */
'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const P = require('../paapi.js');

const near = (a, b, eps = 1e-3) => assert.ok(Math.abs(a - b) <= eps, `${a} ≉ ${b}`);

test('ADC → % giống spec 01 (dry 3000, wet 1300)', () => {
  near(P.adcToMoisturePct(3000, 3000, 1300), 0);
  near(P.adcToMoisturePct(1300, 3000, 1300), 100);
  near(P.adcToMoisturePct(2150, 3000, 1300), 50);
  near(P.adcToMoisturePct(3500, 3000, 1300), 0);
  near(P.adcToMoisturePct(900, 3000, 1300), 100);
  near(P.adcToMoisturePct(2000, 1500, 1500), 0);
  near(P.adcToMoisturePct(2150, 1300, 3000), 50); // đảo chiều dry < wet
});

test('áp giai đoạn sinh trưởng cà chua', () => {
  const t = P.findProfile('tomato');
  const f = P.applyGrowthStage(t, 'flowering');
  assert.equal(f.min, 50);
  assert.equal(f.target, 70);
  near(f.kc, 1.15 * 1.2);
  assert.equal(f.critical, 25);
  assert.equal(f.max, 85);
  assert.deepEqual(P.applyGrowthStage(t, 'default'), t);
  // loài không có bảng giai đoạn → giữ nguyên
  assert.deepEqual(P.applyGrowthStage(P.findProfile('cactus'), 'flowering'), P.findProfile('cactus'));
  assert.deepEqual(P.stagesFor('cactus').map((s) => s.id), ['default']);
  assert.equal(P.stagesFor('tomato').length, 6);
});

test('ngưỡng hiệu lực bị kẹp dưới target − 5', () => {
  assert.equal(P.effectiveThreshold(P.findProfile('tomato')), 45);
  const p = Object.assign({}, P.findProfile('tomato'), { min: 68 });
  assert.equal(P.effectiveThreshold(p), 65);
});

test('thời gian bơm giống paapi_compute_pump_duration_ms', () => {
  const t = P.findProfile('tomato');
  assert.equal(P.pumpDurationMs(70, 70, 0, t), 0);
  assert.equal(P.pumpDurationMs(67, 70, 0, t), 3000);
  assert.equal(P.pumpDurationMs(40, 70, 0, t), 5000); // kẹp max_pump
  assert.equal(P.pumpDurationMs(69.8, 70, 0, t), 1000); // kẹp min_pump
});

test('EMA: mẫu đầu lấy nguyên, sau đó trộn alpha', () => {
  const e = P.createEma(0.2);
  assert.equal(e.update(100), 100);
  near(e.update(0), 80);
});

test('tốc độ khô bằng hồi quy', () => {
  const s = [];
  for (let i = 0; i <= 10; i++) s.push({ tMs: i * 360000, pct: 60 - i * 0.2 }); // −2 %/giờ
  near(P.dryingRatePctPerHour(s, 3600000, 3600000, 0, 5), 2);
  assert.ok(Number.isNaN(P.dryingRatePctPerHour(s.slice(0, 3), 3600000, 3600000, 0, 5)));
  assert.ok(Number.isNaN(P.dryingRatePctPerHour(s, 3600000, 3600000, 2 * 3600000, 5)));
});

function input(over) {
  return Object.assign({
    connected: true, deviceOnline: true, ageMs: 1000, staleMs: 10000,
    soilRaw: 2000, rawMin: 50, rawMax: 4080, moisturePct: 60,
    plant: P.findProfile('tomato'), ratePctPerHour: NaN, horizonHours: 1, moistTolerancePct: 3,
  }, over);
}

test('phân loại: thứ tự ưu tiên an toàn', () => {
  assert.equal(P.classify(input({ connected: false })).code, 'NO_BROKER');
  assert.equal(P.classify(input({ deviceOnline: false })).code, 'DEVICE_OFFLINE');
  assert.equal(P.classify(input({ ageMs: null })).code, 'WAITING');
  assert.equal(P.classify(input({ ageMs: 20000 })).code, 'STALE');
  assert.equal(P.classify(input({ soilRaw: 4095 })).code, 'SENSOR_INVALID');
  assert.equal(P.classify(input({ soilRaw: 0 })).code, 'SENSOR_INVALID');
  assert.equal(P.classify(input({ moisturePct: 85 })).code, 'WATERLOGGED');
  assert.equal(P.classify(input({ moisturePct: 25 })).code, 'CRITICAL');
  assert.equal(P.classify(input({ moisturePct: 45 })).code, 'NEEDS_WATER');
  assert.equal(P.classify(input({ moisturePct: 68 })).code, 'MOIST');
  assert.equal(P.classify(input({ moisturePct: 60 })).code, 'OK');
});

test('phân loại: nhịp nguy cấp bằng 50 % max_pump', () => {
  const r = P.classify(input({ moisturePct: 10 }));
  assert.equal(r.pumpMs, 2500);
});

test('phân loại: dự báo sắp chạm ngưỡng', () => {
  const r = P.classify(input({ moisturePct: 50, ratePctPerHour: 6 }));
  assert.equal(r.code, 'SOON');
  near(r.predicted, 44);
  near(r.hoursToThreshold, 5 / 6);
  assert.equal(P.classify(input({ moisturePct: 60, ratePctPerHour: 6 })).code, 'OK');
});
