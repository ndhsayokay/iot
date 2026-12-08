/*
 * app.js – Web điều khiển từ xa PAAPI.
 *
 * Luồng: MQTT (raw thô) → EMA trên ADC → ADC→% theo hiệu chuẩn → so với hồ sơ cây hiệu lực
 * (paapi.js) → trạng thái cây + gợi ý → giao diện, nhật ký, thông báo trình duyệt.
 * Điều khiển: lệnh pump_on/pump_off/ping qua topic cmd; loài cây/giai đoạn/hiệu chuẩn
 * đồng bộ qua topic config (retained). Giao thức: docs/mqtt-contract.md.
 */
(function () {
  'use strict';

  const P = window.PAAPI;
  const $ = (id) => document.getElementById(id);

  const DEFAULTS = {
    brokerUrl: 'wss://broker.emqx.io:8084/mqtt',
    username: '',
    password: '',
    deviceId: 'esp32-01',
    demo: false,
    dryRaw: 3000,
    wetRaw: 1300,
    rawMin: 50,
    rawMax: 4080,
    lightInvert: true,
    staleSec: 15,
    plant: 'tomato',
    stage: 'default',
    configUpdatedAt: '',
    notify: false,
  };
  const EMA_ALPHA = 0.2;             /* giống bộ lọc đất ở firmware */
  const HISTORY_MAX_MS = 6 * 3600000;
  const HISTORY_MAX_POINTS = 12000;
  const RATE_WINDOW_MS = 3600000;     /* hồi quy tốc độ khô trên 1 giờ gần nhất */
  const RATE_MIN_SPAN_MS = 10 * 60000;
  const ANNOUNCE_DEBOUNCE_MS = 5000;  /* trạng thái phải giữ ≥ 5 s mới ghi nhật ký/thông báo */
  const ACK_TIMEOUT_MS = 6000;
  const ICONS = {
    NO_BROKER: '⇄', DEVICE_OFFLINE: '⏻', WAITING: '…', STALE: '?', SENSOR_INVALID: '✕',
    WATERLOGGED: '≋', CRITICAL: '!', NEEDS_WATER: '▼', SOON: '◔', MOIST: '✓', OK: '✓',
  };
  const LEVEL_ICON = { ok: '✓', info: '◔', warn: '▲', danger: '✕', offline: '◌' };

  /* ------------------------------------------------------------ trạng thái */
  let S = loadSettings();
  /* ?demo=1 / ?demo=0 trên URL bật/tắt chế độ demo (tiện khi trình diễn) */
  const demoParam = new URLSearchParams(location.search).get('demo');
  if (demoParam === '1' || demoParam === '0') {
    S.demo = demoParam === '1';
    localStorage.setItem('paapi.settings', JSON.stringify(S));
  }
  let client = null;
  let connected = false;
  let reconnecting = false;
  let deviceOnline = null;   /* null = chưa biết (không có status retained) */
  let last = null;           /* mẫu raw gần nhất + at (ms máy trình duyệt) */
  let ema = P.createEma(EMA_ALPHA);
  let history = loadHistory();
  let status = null;
  let announced = { code: null };
  let candidate = { code: null, since: 0 };
  let chartWin = 3600000;
  let hoverX = null;
  let durTouched = false;
  let publishConfigOnConnect = false;
  const pending = new Map();
  let logItems = loadJson('paapi.log', []);

  /* ------------------------------------------------------------ lưu trữ */
  function loadJson(key, def) {
    try { const v = JSON.parse(localStorage.getItem(key)); return v === null ? def : v; } catch (e) { return def; }
  }
  function loadSettings() { return Object.assign({}, DEFAULTS, loadJson('paapi.settings', {})); }
  function saveSettings() { localStorage.setItem('paapi.settings', JSON.stringify(S)); }
  function historyKey() { return 'paapi.history.' + (S.demo ? 'demo.' : '') + S.deviceId; }
  function loadHistory() {
    const h = loadJson(historyKey(), []);
    return Array.isArray(h) ? h.filter((p) => Date.now() - p.t <= HISTORY_MAX_MS) : [];
  }
  function saveHistory() {
    try { localStorage.setItem(historyKey(), JSON.stringify(history)); } catch (e) { /* đầy bộ nhớ: bỏ qua */ }
  }
  setInterval(saveHistory, 20000);
  window.addEventListener('beforeunload', saveHistory);

  /* ------------------------------------------------------------ MQTT */
  const topic = (s) => 'paapi/' + S.deviceId + '/' + s;

  function connect() {
    if (client) { try { client.end(true); } catch (e) { /* bỏ qua */ } }
    connected = false; reconnecting = false; deviceOnline = null; last = null;
    ema = P.createEma(EMA_ALPHA);
    pending.forEach((p) => clearTimeout(p.timer)); pending.clear();

    let c;
    if (S.demo) {
      c = window.PAAPISim.createSimClient(S.deviceId);
      addLog('info', 'Chế độ demo: dữ liệu mô phỏng, không phải cây thật.');
    } else if (!window.mqtt) {
      addLog('danger', 'Không tải được thư viện mqtt.js (cần Internet để lấy từ unpkg).');
      client = null; render(); return;
    } else {
      try {
        c = window.mqtt.connect(S.brokerUrl, {
          clientId: 'paapi-web-' + Math.random().toString(16).slice(2, 10),
          username: S.username || undefined,
          password: S.password || undefined,
          clean: true, reconnectPeriod: 3000, connectTimeout: 8000, keepalive: 30,
        });
      } catch (e) {
        addLog('danger', 'URL broker không hợp lệ: ' + e.message);
        client = null; render(); return;
      }
    }
    client = c;
    c.on('connect', () => {
      if (c !== client) return;
      connected = true; reconnecting = false;
      c.subscribe([topic('raw'), topic('status'), topic('ack'), topic('config')], { qos: 1 }, (err) => {
        if (err) addLog('danger', 'Subscribe lỗi: ' + err.message);
      });
      addLog('ok', 'Đã kết nối ' + (S.demo ? 'thiết bị mô phỏng' : S.brokerUrl));
      if (publishConfigOnConnect) { publishConfigOnConnect = false; publishConfig(); }
      render();
    });
    c.on('reconnect', () => { if (c === client) { reconnecting = true; render(); } });
    c.on('close', () => { if (c === client && connected) { connected = false; addLog('warn', 'Mất kết nối broker.'); render(); } });
    c.on('offline', () => { if (c === client) { connected = false; render(); } });
    c.on('error', (e) => { if (c === client) addLog('danger', 'MQTT: ' + (e && e.message ? e.message : e)); });
    c.on('message', (t, buf) => { if (c === client) onMessage(t, buf); });
    render();
  }

  function decode(buf) {
    return typeof buf === 'string' ? buf : new TextDecoder().decode(buf);
  }

  function onMessage(t, buf) {
    const text = decode(buf);
    const kind = t.slice(topic('').length);
    if (kind === 'status') {
      const online = text.trim() === 'online';
      if (deviceOnline !== null && online !== deviceOnline) {
        addLog(online ? 'ok' : 'warn', online ? 'Thiết bị đã online.' : 'Thiết bị báo offline (LWT).');
      }
      deviceOnline = online;
      render();
      return;
    }
    let obj;
    try { obj = JSON.parse(text); } catch (e) { addLog('warn', 'Payload ' + kind + ' không phải JSON.'); return; }
    if (kind === 'raw') onRaw(obj);
    else if (kind === 'ack') onAck(obj);
    else if (kind === 'config') onRemoteConfig(obj);
  }

  function onRaw(d) {
    const raw = Number(d.soil_raw);
    if (!Number.isFinite(raw)) { addLog('warn', 'Mẫu raw thiếu soil_raw.'); return; }
    const now = Date.now();
    const pump = !!d.pump;

    if (last && Number.isFinite(d.seq) && Number.isFinite(last.seq) && d.seq < last.seq) {
      addLog('warn', 'Thiết bị vừa khởi động lại (seq ' + last.seq + ' → ' + d.seq + ').');
    }
    if (last && last.pump !== pump) {
      addLog('info', pump ? 'Bơm BẬT' + (d.pump_left_ms ? ' (' + (d.pump_left_ms / 1000).toFixed(1) + ' s)' : '') + '.' : 'Bơm TẮT.');
    }
    /* Mẫu ngoài dải hợp lệ không được đưa vào EMA để không làm hỏng giá trị lọc */
    const valid = raw > S.rawMin && raw < S.rawMax;
    const f = valid ? ema.update(raw) : NaN;

    last = Object.assign({}, d, { soil_raw: raw, pump, at: now });
    history.push({ t: now, raw, f: Number.isFinite(f) ? Math.round(f * 10) / 10 : null,
      light: Number.isFinite(Number(d.light_raw)) ? Number(d.light_raw) : null, pump });
    trimHistory(now);
    render();
  }

  function trimHistory(now) {
    let i = 0;
    while (i < history.length && now - history[i].t > HISTORY_MAX_MS) i++;
    if (i) history.splice(0, i);
    if (history.length > HISTORY_MAX_POINTS) history.splice(0, history.length - HISTORY_MAX_POINTS);
  }

  function sendCmd(cmd, extra) {
    if (!client || !connected) { toast('Chưa kết nối broker.'); return; }
    const id = Math.random().toString(36).slice(2, 8);
    const msg = Object.assign({ id, cmd }, extra || {});
    client.publish(topic('cmd'), JSON.stringify(msg), { qos: 1 });
    const timer = setTimeout(() => {
      pending.delete(id);
      addLog('warn', 'Không có phản hồi cho lệnh ' + cmd + ' sau ' + ACK_TIMEOUT_MS / 1000 + ' s.');
    }, ACK_TIMEOUT_MS);
    pending.set(id, { cmd, at: performance.now(), timer });
    addLog('info', 'Đã gửi lệnh ' + describeCmd(msg) + '.');
  }

  function describeCmd(m) {
    if (m.cmd === 'pump_on') return 'tưới ' + (m.duration_ms / 1000).toFixed(1) + ' s';
    if (m.cmd === 'pump_off') return 'dừng bơm';
    return m.cmd;
  }

  function onAck(a) {
    const p = a && pending.get(a.id);
    if (p) { clearTimeout(p.timer); pending.delete(a.id); }
    const rtt = p ? ' · ' + Math.round(performance.now() - p.at) + ' ms' : '';
    if (a.ok) {
      const what = a.cmd === 'pump_on' ? 'bơm ' + ((a.duration_ms || 0) / 1000).toFixed(1) + ' s'
        : a.cmd === 'pump_off' ? 'đã dừng bơm' : a.cmd === 'ping' ? 'pong' : (a.msg || a.cmd);
      addLog('ok', 'Thiết bị xác nhận: ' + what + rtt + '.');
    } else {
      addLog('danger', 'Thiết bị từ chối lệnh ' + (a.cmd || '?') + ': ' + (a.msg || 'không rõ lý do') + rtt + '.');
    }
  }

  function publishConfig() {
    if (!client || !connected) { publishConfigOnConnect = true; return; }
    S.configUpdatedAt = new Date().toISOString();
    saveSettings();
    client.publish(topic('config'), JSON.stringify({
      plant: S.plant, stage: S.stage, dry_raw: S.dryRaw, wet_raw: S.wetRaw, updated_at: S.configUpdatedAt,
    }), { qos: 1, retain: true });
  }

  function onRemoteConfig(c) {
    if (!c || typeof c.updated_at !== 'string' || !(c.updated_at > S.configUpdatedAt)) return;
    const changes = [];
    if (P.findProfile(c.plant) && c.plant !== S.plant) { S.plant = c.plant; changes.push('loài cây'); }
    const stageOk = P.stagesFor(S.plant).some((s) => s.id === c.stage);
    const stage = stageOk ? c.stage : 'default';
    if (stage !== S.stage) { S.stage = stage; changes.push('giai đoạn'); }
    const rawOk = (v) => Number.isInteger(v) && v >= 0 && v <= 4095;
    if (rawOk(c.dry_raw) && rawOk(c.wet_raw) && c.dry_raw !== c.wet_raw &&
        (c.dry_raw !== S.dryRaw || c.wet_raw !== S.wetRaw)) {
      S.dryRaw = c.dry_raw; S.wetRaw = c.wet_raw; changes.push('hiệu chuẩn');
    }
    S.configUpdatedAt = c.updated_at;
    saveSettings();
    if (changes.length) {
      addLog('info', 'Đồng bộ cấu hình (' + changes.join(', ') + ') từ thiết bị/trình duyệt khác.');
      durTouched = false;
      fillPlantControls();
      render();
    }
  }

  /* ------------------------------------------------------------ tính toán */
  function effectivePlant() {
    return P.applyGrowthStage(P.findProfile(S.plant) || P.findProfile('tomato'), S.stage);
  }
  const pctOf = (f) => P.adcToMoisturePct(f, S.dryRaw, S.wetRaw);

  /* Tốc độ khô: chỉ dùng mẫu sau lần bơm cuối + thời gian chờ thấm (tránh tính nước vừa tưới). */
  function dryingRate(now, plant) {
    let start = 0;
    for (let i = history.length - 1; i >= 0; i--) {
      if (history[i].pump) { start = history[i].t + plant.soakMs; break; }
    }
    const samples = [];
    for (const p of history) if (p.t >= start && p.f !== null) samples.push({ tMs: p.t, pct: pctOf(p.f) });
    return P.dryingRatePctPerHour(samples, now, RATE_WINDOW_MS, RATE_MIN_SPAN_MS, 10);
  }

  function evaluate() {
    const now = Date.now();
    const plant = effectivePlant();
    const m = last && ema.initialized ? pctOf(ema.value) : NaN;
    const rate = dryingRate(now, plant);
    const st = P.classify({
      connected, deviceOnline, ageMs: last ? now - last.at : null, staleMs: S.staleSec * 1000,
      soilRaw: last ? last.soil_raw : NaN, rawMin: S.rawMin, rawMax: S.rawMax,
      moisturePct: m, plant, ratePctPerHour: rate, horizonHours: 1, moistTolerancePct: 3,
    });
    return Object.assign(st, { plant, moisture: m, rate, now });
  }

  /* ------------------------------------------------------------ hiển thị */
  function render() {
    status = evaluate();
    announce(status);
    renderTop();
    renderStatus(status);
    renderTiles(status);
    renderControls(status);
    drawChart(status);
    if (!$('tableWrap').classList.contains('hidden')) renderTable();
  }

  function renderTop() {
    const pb = $('pillBroker');
    pb.className = 'pill ' + (connected ? 'on' : reconnecting ? 'wait' : client ? 'off' : '');
    pb.lastElementChild.textContent = connected ? 'Broker' : reconnecting ? 'Đang kết nối lại…' : 'Broker ngắt';
    const pd = $('pillDevice');
    const fresh = last && Date.now() - last.at <= S.staleSec * 1000;
    pd.className = 'pill ' + (deviceOnline === false ? 'off' : fresh ? 'on' : last ? 'wait' : '');
    pd.lastElementChild.textContent = deviceOnline === false ? 'Thiết bị offline' : fresh ? 'Thiết bị online' : last ? 'Thiết bị im lặng' : 'Thiết bị';
    $('pillDemo').classList.toggle('hidden', !S.demo);
    let host = S.brokerUrl;
    try { host = new URL(S.brokerUrl).host; } catch (e) { /* giữ nguyên */ }
    $('deviceLabel').textContent = S.deviceId + ' · ' + (S.demo ? 'mô phỏng' : host);
  }

  function renderStatus(st) {
    const card = $('statusCard');
    card.dataset.level = st.level;
    $('statusIcon').textContent = ICONS[st.code] || LEVEL_ICON[st.level];
    $('statusTitle').textContent = st.title;
    $('statusDetail').textContent = st.detail;
    const stageName = (P.STAGES.find((s) => s.id === S.stage) || {}).name || S.stage;
    $('plantLabel').textContent = st.plant.name + ' · ' + stageName;
    $('emptyActions').classList.toggle('hidden', S.demo || !['NO_BROKER', 'WAITING', 'DEVICE_OFFLINE'].includes(st.code));

    /* Thang: [0,critical] nguy cấp · [critical,ngưỡng] cần tưới · [ngưỡng,max] tốt · [max,100] úng */
    const p = st.plant;
    const zones = [[0, p.critical, '--critical'], [p.critical, st.threshold, '--serious'],
      [st.threshold, p.max, '--good'], [p.max, 100, '--warning']];
    $('gaugeTrack').innerHTML = zones.filter((z) => z[1] > z[0])
      .map((z) => '<span style="flex:' + (z[1] - z[0]) + ';background:var(' + z[2] + ')"></span>').join('');
    const marks = [[p.critical, 'nguy cấp'], [st.threshold, 'ngưỡng'], [p.target, 'mục tiêu'], [p.max, 'úng']];
    $('gaugeScale').innerHTML = marks.map((mk) =>
      '<span style="left:' + mk[0] + '%">' + mk[1] + '<br>' + Math.round(mk[0]) + '%</span>').join('');
    const mk = $('gaugeMarker');
    const has = Number.isFinite(st.moisture) && !['NO_BROKER', 'WAITING', 'SENSOR_INVALID'].includes(st.code);
    mk.style.visibility = has ? 'visible' : 'hidden';
    if (has) {
      mk.style.left = P.clamp(st.moisture, 0, 100) + '%';
      $('gaugeValue').textContent = st.moisture.toFixed(0) + ' %';
    }
  }

  function fmtTime(t, sec) {
    return new Date(t).toLocaleTimeString('vi-VN', { hour: '2-digit', minute: '2-digit', second: sec ? '2-digit' : undefined });
  }

  function renderTiles(st) {
    const p = st.plant;
    const hasM = Number.isFinite(st.moisture) && st.code !== 'SENSOR_INVALID';
    $('tMoisture').textContent = hasM ? st.moisture.toFixed(1) + ' %' : '—';
    $('tMoistureSub').textContent = 'ngưỡng ' + st.threshold.toFixed(0) + ' · mục tiêu ' + p.target + ' %';
    $('tSoilRaw').textContent = last ? String(last.soil_raw) : '—';
    $('tSoilRawSub').textContent = 'khô ' + S.dryRaw + ' / ướt ' + S.wetRaw;

    if (Number.isFinite(st.rate) && hasM) {
      $('tRate').textContent = st.rate >= 0 ? st.rate.toFixed(1) + ' %/giờ' : '+' + (-st.rate).toFixed(1) + ' %/giờ';
      $('tRateSub').textContent = st.rate > 0
        ? 'dự báo 1 giờ: ' + Math.max(0, st.predicted).toFixed(0) + ' %'
        : 'đang ẩm lên / ổn định';
    } else {
      $('tRate').textContent = '—';
      $('tRateSub').textContent = 'cần ≥ 10 phút dữ liệu (sau lần bơm cuối)';
    }

    const lr = last ? Number(last.light_raw) : NaN;
    $('tLight').textContent = Number.isFinite(lr) ? P.lightPct(lr, S.lightInvert).toFixed(0) + ' %' : '—';
    $('tLightSub').textContent = Number.isFinite(lr) ? 'ADC ' + lr + ' · tương đối, chưa ra lux' : 'ADC —';

    const tile = $('tilePump');
    const on = !!(last && last.pump);
    tile.classList.toggle('running', on);
    $('tPump').textContent = last ? (on ? 'Đang bơm' : 'Tắt') : '—';
    if (on && last.pump_left_ms) {
      $('tPumpSub').textContent = 'còn ~' + Math.max(0, (last.pump_left_ms - (Date.now() - last.at)) / 1000).toFixed(0) + ' s';
    } else {
      let lastPump = null;
      for (let i = history.length - 1; i >= 0; i--) if (history[i].pump) { lastPump = history[i].t; break; }
      $('tPumpSub').textContent = lastPump ? 'lần cuối ' + fmtTime(lastPump) : 'chưa bơm trong 6 giờ qua';
    }

    if (last) {
      const age = Math.round((Date.now() - last.at) / 1000);
      $('tAge').textContent = age <= 1 ? 'vừa xong' : age + ' s trước';
      $('tAgeSub').textContent = (Number.isFinite(last.rssi) ? 'Wi-Fi ' + last.rssi + ' dBm · ' : '') + 'mẫu #' + (last.seq !== undefined ? last.seq : '?');
    } else {
      $('tAge').textContent = '—';
      $('tAgeSub').textContent = connected ? 'chờ mẫu đầu tiên' : 'chưa kết nối';
    }
  }

  function fillPlantControls() {
    $('selPlant').innerHTML = P.PROFILES.map((p) =>
      '<option value="' + p.id + '"' + (p.id === S.plant ? ' selected' : '') + '>' + p.name + '</option>').join('');
    const stages = P.stagesFor(S.plant);
    if (!stages.some((s) => s.id === S.stage)) S.stage = 'default';
    $('selStage').innerHTML = stages.map((s) =>
      '<option value="' + s.id + '"' + (s.id === S.stage ? ' selected' : '') + '>' + s.name + '</option>').join('');
    $('selStage').disabled = stages.length <= 1;
    $('selStage').title = stages.length <= 1 ? 'Loài này chưa có bảng giai đoạn sinh trưởng' : '';
  }

  function renderControls(st) {
    const p = st.plant;
    const range = $('pumpDur');
    range.max = String(p.maxPumpMs);
    if (!durTouched) range.value = String(st.pumpMs || Math.min(2000, p.maxPumpMs));
    $('pumpDurLabel').textContent = (Number(range.value) / 1000).toFixed(2).replace(/0$/, '') + ' s';
    $('pumpHint').textContent = (st.pumpMs ? 'Gợi ý PAAPI: ' + (st.pumpMs / 1000).toFixed(1) + ' s (K mặc định 1 %/s). ' : '') +
      'Tối đa ' + p.maxPumpMs / 1000 + ' s/nhịp theo hồ sơ; chờ thấm ' + Math.round(p.soakMs / 60000) + ' phút giữa các nhịp. Thiết bị tự tắt bơm khi hết giờ.';

    const live = connected && deviceOnline !== false && last && Date.now() - last.at <= S.staleSec * 1000;
    $('btnPump').disabled = !live;
    $('btnStop').disabled = !connected;
    $('btnPing').disabled = !connected;

    $('profileInfo').innerHTML = [
      ['Nguy cấp', p.critical + ' %'], ['Ngưỡng tưới hiệu lực', st.threshold.toFixed(0) + ' %'],
      ['Mục tiêu', p.target + ' %'], ['Úng (tối đa)', p.max + ' %'], ['Kc', p.kc.toFixed(2)],
      ['Nhịp bơm tối đa', p.maxPumpMs / 1000 + ' s × ' + p.maxPulses], ['Khoảng nghỉ tối thiểu', P.formatHours(p.minIntervalMs / 3600000)],
    ].map((r) => '<dt>' + r[0] + '</dt><dd>' + r[1] + '</dd>').join('');

    const nb = $('btnNotify');
    const perm = 'Notification' in window ? Notification.permission : 'unsupported';
    nb.textContent = perm === 'unsupported' ? '🔕 Trình duyệt không hỗ trợ' : S.notify && perm === 'granted' ? '🔔 Thông báo: bật' : '🔕 Bật thông báo trình duyệt';
    nb.disabled = perm === 'unsupported' || perm === 'denied';
  }

  /* ------------------------------------------------------------ biểu đồ */
  function cssVar(name) { return getComputedStyle(document.documentElement).getPropertyValue(name).trim(); }

  function windowPoints(now) {
    const from = now - chartWin;
    let lo = 0, hi = history.length;
    while (lo < hi) { const mid = (lo + hi) >> 1; if (history[mid].t < from) lo = mid + 1; else hi = mid; }
    return history.slice(lo);
  }

  function drawChart(st) {
    const canvas = $('chart');
    const wrap = $('chartWrap');
    const dpr = window.devicePixelRatio || 1;
    const W = wrap.clientWidth, H = wrap.clientHeight;
    if (canvas.width !== Math.round(W * dpr) || canvas.height !== Math.round(H * dpr)) {
      canvas.width = Math.round(W * dpr); canvas.height = Math.round(H * dpr);
    }
    const g = canvas.getContext('2d');
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    g.clearRect(0, 0, W, H);

    const pad = { l: 34, r: 92, t: 10, b: 24 };
    const pw = W - pad.l - pad.r, ph = H - pad.t - pad.b;
    const now = st.now, from = now - chartWin;
    const X = (t) => pad.l + ((t - from) / chartWin) * pw;
    const Y = (v) => pad.t + (1 - v / 100) * ph;
    const textSec = cssVar('--text-secondary');
    g.font = '11px system-ui, sans-serif';

    /* Lưới & trục (nhạt) */
    g.strokeStyle = cssVar('--grid'); g.lineWidth = 1; g.fillStyle = textSec; g.textAlign = 'right'; g.textBaseline = 'middle';
    for (const v of [0, 25, 50, 75, 100]) {
      g.beginPath(); g.moveTo(pad.l, Math.round(Y(v)) + .5); g.lineTo(pad.l + pw, Math.round(Y(v)) + .5); g.stroke();
      g.fillText(v + '%', pad.l - 6, Y(v));
    }
    g.textAlign = 'center'; g.textBaseline = 'top';
    const step = chartWin <= 900000 ? 180000 : chartWin <= 3600000 ? 900000 : 3600000;
    for (let t = Math.ceil(from / step) * step; t <= now; t += step) g.fillText(fmtTime(t), X(t), pad.t + ph + 6);

    const pts = windowPoints(now);

    /* Dải bơm */
    g.fillStyle = cssVar('--pump-band');
    for (let i = 0; i < pts.length; i++) {
      if (!pts[i].pump) continue;
      let j = i; while (j + 1 < pts.length && pts[j + 1].pump) j++;
      const x0 = X(pts[i].t), x1 = Math.max(X(j + 1 < pts.length ? pts[j + 1].t : pts[j].t), x0 + 3);
      g.fillRect(x0, pad.t, x1 - x0, ph);
      i = j;
    }

    /* Đường ngưỡng + nhãn trực tiếp (đẩy nhãn khi sát nhau) */
    const p = st.plant;
    const refs = [
      { v: p.max, name: 'úng', c: '--warning' }, { v: p.target, name: 'mục tiêu', c: '--good' },
      { v: st.threshold, name: 'ngưỡng', c: '--serious' }, { v: p.critical, name: 'nguy cấp', c: '--critical' },
    ];
    let prevY = -Infinity;
    g.textAlign = 'left'; g.textBaseline = 'middle';
    for (const r of refs) {
      const y = Math.round(Y(r.v)) + .5;
      g.strokeStyle = cssVar(r.c); g.setLineDash([4, 4]); g.lineWidth = 1;
      g.beginPath(); g.moveTo(pad.l, y); g.lineTo(pad.l + pw, y); g.stroke(); g.setLineDash([]);
      const ly = Math.max(y, prevY + 13); prevY = ly;
      g.fillStyle = cssVar(r.c); g.fillRect(pad.l + pw + 6, ly - 4, 8, 8);
      g.fillStyle = textSec; g.fillText(r.name + ' ' + Math.round(r.v) + '%', pad.l + pw + 18, ly);
    }

    /* Đường độ ẩm (ngắt khi mất dữ liệu) */
    const gapMs = S.staleSec * 1000;
    g.strokeStyle = cssVar('--series-1'); g.lineWidth = 2; g.lineJoin = 'round'; g.lineCap = 'round';
    g.beginPath();
    let prev = null, lastPt = null;
    for (const q of pts) {
      if (q.f === null) { prev = null; continue; }
      const x = X(q.t), y = Y(pctOf(q.f));
      if (!prev || q.t - prev.t > gapMs) g.moveTo(x, y); else g.lineTo(x, y);
      prev = q; lastPt = { x, y };
    }
    g.stroke();
    if (lastPt) dot(g, lastPt.x, lastPt.y, cssVar('--series-1'), cssVar('--surface-1'));

    if (!pts.some((q) => q.f !== null)) {
      g.fillStyle = textSec; g.textAlign = 'center'; g.textBaseline = 'middle'; g.font = '13px system-ui, sans-serif';
      g.fillText('Chưa có dữ liệu trong khoảng này', pad.l + pw / 2, pad.t + ph / 2);
    }

    /* Lớp hover: thước dọc + tooltip mẫu gần nhất */
    const tip = $('tooltip');
    if (hoverX === null || hoverX < pad.l || hoverX > pad.l + pw || !pts.length) { tip.classList.add('hidden'); return; }
    const tHover = from + ((hoverX - pad.l) / pw) * chartWin;
    let best = null;
    for (const q of pts) if (!best || Math.abs(q.t - tHover) < Math.abs(best.t - tHover)) best = q;
    const bx = X(best.t);
    g.strokeStyle = textSec; g.lineWidth = 1;
    g.beginPath(); g.moveTo(Math.round(bx) + .5, pad.t); g.lineTo(Math.round(bx) + .5, pad.t + ph); g.stroke();
    const pct = best.f === null ? null : pctOf(best.f);
    if (pct !== null) dot(g, bx, Y(pct), cssVar('--series-1'), cssVar('--surface-1'));
    tip.innerHTML = fmtTime(best.t, true) + '<br><b>' + (pct === null ? 'cảm biến lỗi' : pct.toFixed(1) + ' %') + '</b>' +
      '<br><span class="muted">ADC ' + best.raw + (best.pump ? ' · đang bơm' : '') + '</span>';
    tip.classList.remove('hidden');
    const tw = tip.offsetWidth;
    tip.style.left = (bx + 12 + tw > W ? bx - 12 - tw : bx + 12) + 'px';
    tip.style.top = (pct === null ? pad.t : P.clamp(Y(pct) - 30, 0, H - 70)) + 'px';
  }

  function dot(g, x, y, fill, ring) {
    g.beginPath(); g.arc(x, y, 5, 0, Math.PI * 2); g.fillStyle = ring; g.fill();
    g.beginPath(); g.arc(x, y, 4, 0, Math.PI * 2); g.fillStyle = fill; g.fill();
  }

  function renderTable() {
    const rows = history.slice(-60).reverse();
    $('tableBody').innerHTML = rows.map((q) =>
      '<tr><td>' + fmtTime(q.t, true) + '</td><td>' + q.raw + '</td><td>' + (q.f === null ? '—' : pctOf(q.f).toFixed(1)) +
      '</td><td>' + (q.light === null ? '—' : q.light) + '</td><td>' + (q.pump ? 'bật' : '') + '</td></tr>').join('') ||
      '<tr><td colspan="5">Chưa có dữ liệu</td></tr>';
  }

  /* ------------------------------------------------------------ nhật ký & thông báo */
  function addLog(level, text) {
    logItems.unshift({ t: Date.now(), level, text });
    if (logItems.length > 200) logItems.length = 200;
    localStorage.setItem('paapi.log', JSON.stringify(logItems));
    renderLog();
  }

  function renderLog() {
    $('log').innerHTML = logItems.map((e) =>
      '<li class="' + e.level + '"><time>' + fmtTime(e.t, true) + '</time><span aria-hidden="true">' +
      (LEVEL_ICON[e.level] || '·') + '</span><span>' + escapeHtml(e.text) + '</span></li>').join('');
  }

  function escapeHtml(s) {
    return String(s).replace(/[&<>"']/g, (ch) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[ch]));
  }

  /* Ghi nhật ký/thông báo khi trạng thái cây đổi và giữ ổn định ≥ ANNOUNCE_DEBOUNCE_MS
   * (tránh nhảy liên tục quanh ngưỡng do nhiễu). */
  function announce(st) {
    if (st.code !== candidate.code) { candidate = { code: st.code, since: st.now }; return; }
    if (st.code === announced.code || st.now - candidate.since < ANNOUNCE_DEBOUNCE_MS) return;
    const first = announced.code === null;
    announced = { code: st.code };
    if (first && ['NO_BROKER', 'WAITING'].includes(st.code)) return;
    if (st.code === 'WAITING' || st.code === 'NO_BROKER') return;
    addLog(st.level === 'offline' ? 'warn' : st.level, st.plant.name + ': ' + st.title + ' – ' + st.detail);
    if (['danger', 'warn', 'offline'].includes(st.level) || (st.level === 'info' && st.code === 'SOON')) {
      notify(st.plant.name + ': ' + st.title, st.detail);
    }
  }

  function notify(title, body) {
    if (!S.notify || !('Notification' in window) || Notification.permission !== 'granted') return;
    try { new Notification(title, { body, tag: 'paapi-' + S.deviceId }); } catch (e) { /* Android cần service worker: bỏ qua */ }
  }

  let toastTimer = null;
  function toast(msg) {
    const t = $('toast');
    t.textContent = msg; t.classList.remove('hidden');
    clearTimeout(toastTimer); toastTimer = setTimeout(() => t.classList.add('hidden'), 3000);
  }

  /* ------------------------------------------------------------ sự kiện */
  $('pumpDur').addEventListener('input', () => { durTouched = true; renderControls(status); });

  $('btnPump').addEventListener('click', () => {
    const d = Number($('pumpDur').value);
    const st = status;
    const warn = {
      WATERLOGGED: 'Đất đang quá ẩm (nguy cơ úng). PAAPI sẽ KHÔNG tưới lúc này.',
      SENSOR_INVALID: 'Cảm biến độ ẩm đang lỗi – không biết đất khô hay ướt.',
      MOIST: 'Đất đã đủ ẩm.',
    }[st.code];
    if (last && last.pump && !confirm('Bơm đang chạy. Gửi lệnh mới sẽ đặt lại thời gian bơm. Tiếp tục?')) return;
    if (warn && !confirm(warn + '\nVẫn tưới ' + (d / 1000).toFixed(1) + ' s?')) return;
    sendCmd('pump_on', { duration_ms: d });
  });
  $('btnStop').addEventListener('click', () => sendCmd('pump_off'));
  $('btnPing').addEventListener('click', () => sendCmd('ping'));

  $('selPlant').addEventListener('change', (e) => {
    S.plant = e.target.value; S.stage = 'default'; durTouched = false;
    saveSettings(); fillPlantControls(); publishConfig();
    addLog('info', 'Đổi loài cây: ' + effectivePlant().name + '.');
    render();
  });
  $('selStage').addEventListener('change', (e) => {
    S.stage = e.target.value; durTouched = false;
    saveSettings(); publishConfig();
    addLog('info', 'Đổi giai đoạn: ' + e.target.selectedOptions[0].textContent + '.');
    render();
  });

  document.querySelectorAll('.seg button[data-win]').forEach((b) => b.addEventListener('click', () => {
    document.querySelectorAll('.seg button[data-win]').forEach((x) => x.classList.toggle('on', x === b));
    chartWin = Number(b.dataset.win);
    render();
  }));
  $('btnTable').addEventListener('click', () => {
    const w = $('tableWrap');
    w.classList.toggle('hidden');
    $('btnTable').classList.toggle('on', !w.classList.contains('hidden'));
    render();
  });
  const chartEl = $('chart');
  chartEl.addEventListener('mousemove', (e) => { hoverX = e.offsetX; drawChart(status); });
  chartEl.addEventListener('mouseleave', () => { hoverX = null; drawChart(status); });
  window.addEventListener('resize', () => drawChart(status));

  $('btnNotify').addEventListener('click', async () => {
    if (!('Notification' in window)) return;
    if (S.notify && Notification.permission === 'granted') { S.notify = false; saveSettings(); renderControls(status); return; }
    const perm = await Notification.requestPermission();
    S.notify = perm === 'granted';
    saveSettings();
    if (S.notify) notify('PAAPI', 'Đã bật thông báo trạng thái cây.');
    renderControls(status);
  });
  $('btnClearLog').addEventListener('click', () => { logItems = []; localStorage.setItem('paapi.log', '[]'); renderLog(); });

  /* Cài đặt */
  const dlg = $('dlgSettings');
  const form = $('formSettings');
  function openSettings() {
    for (const el of form.elements) {
      if (!el.name || !(el.name in S)) continue;
      if (el.type === 'checkbox') el.checked = !!S[el.name]; else el.value = S[el.name];
    }
    updateTopicPreview();
    dlg.showModal();
  }
  function updateTopicPreview() { $('topicPreview').textContent = 'paapi/' + (form.elements.deviceId.value || '…') + '/#'; }
  form.elements.deviceId.addEventListener('input', updateTopicPreview);
  $('btnSettings').addEventListener('click', openSettings);
  $('btnOpenSettings2').addEventListener('click', openSettings);
  $('btnStartDemo').addEventListener('click', () => {
    saveHistory();
    S.demo = true; saveSettings(); history = loadHistory(); connect();
  });
  $('btnCalDry').addEventListener('click', () => {
    if (!last) return toast('Chưa có mẫu ADC.');
    form.elements.dryRaw.value = Math.round(ema.initialized ? ema.value : last.soil_raw);
  });
  $('btnCalWet').addEventListener('click', () => {
    if (!last) return toast('Chưa có mẫu ADC.');
    form.elements.wetRaw.value = Math.round(ema.initialized ? ema.value : last.soil_raw);
  });
  $('btnClearHistory').addEventListener('click', () => {
    if (!confirm('Xoá toàn bộ lịch sử đo của ' + S.deviceId + ' trên trình duyệt này?')) return;
    history = []; saveHistory(); render(); toast('Đã xoá lịch sử.');
  });

  dlg.addEventListener('close', () => {
    if (dlg.returnValue !== 'save') return;
    const f = form.elements;
    const dry = parseInt(f.dryRaw.value, 10), wet = parseInt(f.wetRaw.value, 10);
    if (dry === wet) { toast('ADC khô và ướt phải khác nhau.'); return; }
    const calChanged = dry !== S.dryRaw || wet !== S.wetRaw;
    saveHistory();
    Object.assign(S, {
      brokerUrl: f.brokerUrl.value.trim(), username: f.username.value, password: f.password.value,
      deviceId: f.deviceId.value.trim(), demo: f.demo.checked, dryRaw: dry, wetRaw: wet,
      rawMin: parseInt(f.rawMin.value, 10) || 0, rawMax: parseInt(f.rawMax.value, 10) || 4095,
      lightInvert: f.lightInvert.checked, staleSec: Math.max(3, parseInt(f.staleSec.value, 10) || 15),
    });
    saveSettings();
    history = loadHistory();
    if (calChanged) { publishConfigOnConnect = true; addLog('info', 'Hiệu chuẩn mới: khô ' + dry + ', ướt ' + wet + '.'); }
    announced = { code: null };
    connect();
  });

  /* ------------------------------------------------------------ khởi động */
  fillPlantControls();
  renderLog();
  setInterval(render, 1000); /* cập nhật tuổi mẫu, đếm ngược bơm, phát hiện mất tín hiệu */
  connect();
})();
