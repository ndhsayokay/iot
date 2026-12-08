/*
 * simulator.js – Thiết bị giả cho chế độ demo. Có cùng giao diện tối thiểu với client mqtt.js
 * (on / subscribe / publish / end) và phát đúng payload theo docs/mqtt-contract.md,
 * nên app.js không phân biệt demo với broker thật.
 *
 * Mô hình chậu: độ ẩm giảm ~1.5 %/phút (tăng tốc để thấy chuyển trạng thái), bơm tăng ~1 %/s.
 */
(function (root) {
  'use strict';

  const DRY = 3000, WET = 1300;
  const SAMPLE_MS = 2000;
  const MAX_MANUAL_PUMP_MS = 15000; /* trùng giới hạn cứng của sketch mqtt_raw */

  function createSimClient(deviceId) {
    const handlers = {};
    const retained = {};
    const prefix = 'paapi/' + deviceId + '/';
    let moisture = 52;
    let seq = 0;
    let pumpUntil = 0;
    let timers = [];
    let ended = false;
    const t0 = Date.now();

    function emit(ev, ...args) { (handlers[ev] || []).forEach((cb) => cb(...args)); }
    function deliver(topic, obj, retain) {
      const payload = typeof obj === 'string' ? obj : JSON.stringify(obj);
      if (retain) retained[topic] = payload;
      setTimeout(() => !ended && emit('message', topic, new TextEncoder().encode(payload), { retain: false }), 20 + Math.random() * 60);
    }

    function tick() {
      const now = Date.now();
      const pumping = now < pumpUntil;
      moisture += pumping ? 1.0 * (SAMPLE_MS / 1000) : -1.5 * (SAMPLE_MS / 60000);
      moisture = Math.max(3, Math.min(98, moisture));
      const soilRaw = Math.round(DRY - (moisture / 100) * (DRY - WET) + (Math.random() - 0.5) * 30);
      const hour = new Date().getHours() + new Date().getMinutes() / 60;
      const sun = Math.max(0, Math.sin(((hour - 6) / 12) * Math.PI));
      const lightRaw = Math.round(3900 - sun * 3000 + (Math.random() - 0.5) * 60);
      deliver(prefix + 'raw', {
        seq: ++seq, uptime_ms: now - t0, soil_raw: soilRaw, light_raw: lightRaw,
        pump: pumping, pump_left_ms: pumping ? pumpUntil - now : 0, rssi: -55 - Math.round(Math.random() * 10),
      });
    }

    function handleCmd(payload) {
      let c;
      try { c = JSON.parse(payload); } catch (e) { return deliver(prefix + 'ack', { ok: false, msg: 'bad json' }); }
      const ack = { id: c.id, cmd: c.cmd, ok: true };
      if (c.cmd === 'pump_on') {
        const d = Math.max(500, Math.min(MAX_MANUAL_PUMP_MS, Number(c.duration_ms) || 0));
        pumpUntil = Date.now() + d;
        ack.duration_ms = d; ack.msg = 'pump on';
      } else if (c.cmd === 'pump_off') {
        pumpUntil = 0; ack.msg = 'pump off';
      } else if (c.cmd === 'ping') {
        ack.msg = 'pong';
      } else {
        ack.ok = false; ack.msg = 'unknown cmd';
      }
      deliver(prefix + 'ack', ack);
      setTimeout(tick, 150); /* gửi mẫu mới ngay để thấy trạng thái bơm */
    }

    const client = {
      connected: false,
      on(ev, cb) { (handlers[ev] = handlers[ev] || []).push(cb); return client; },
      subscribe(topics, opts, cb) {
        const list = Array.isArray(topics) ? topics : [topics];
        if (typeof opts === 'function') cb = opts;
        if (cb) setTimeout(() => cb(null, list.map((t) => ({ topic: t, qos: 1 }))), 10);
        /* gửi lại retained giống broker */
        setTimeout(() => Object.keys(retained).forEach((t) => {
          if (list.includes(t)) emit('message', t, new TextEncoder().encode(retained[t]), { retain: true });
        }), 30);
        return client;
      },
      publish(topic, payload, opts, cb) {
        if (typeof opts === 'function') cb = opts;
        if (opts && opts.retain) retained[topic] = String(payload);
        if (topic === prefix + 'cmd') handleCmd(String(payload));
        else if (topic === prefix + 'config') deliver(topic, String(payload), false);
        if (cb) setTimeout(() => cb(null), 10);
        return client;
      },
      end() {
        ended = true;
        timers.forEach(clearInterval);
        timers = [];
        client.connected = false;
        emit('close');
        return client;
      },
    };

    setTimeout(() => {
      if (ended) return;
      client.connected = true;
      retained[prefix + 'status'] = 'online';
      emit('connect');
      tick();
      timers.push(setInterval(tick, SAMPLE_MS));
    }, 300);
    return client;
  }

  root.PAAPISim = { createSimClient };
})(typeof self !== 'undefined' ? self : this);
