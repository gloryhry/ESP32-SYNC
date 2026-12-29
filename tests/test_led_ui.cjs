/* Execute the real page script with controllable HTTP responses and a small DOM.
 * These tests exercise races between loading, editing, saving and reconnecting. */
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const SyncTime = require('../main/web/time.js');
const app = fs.readFileSync(require.resolve('../main/web/app.js'), 'utf8');
const html = fs.readFileSync(require.resolve('../main/web/index.html'), 'utf8');
assert(!html.includes("C3 SUPERMINI"));
const flush = () => new Promise(resolve => setImmediate(resolve));
const config = value => ({ ssid: 'ESP32_SYNC', password_set: false, applying: false, led_duration_ms: value });
const status = (value = 300, running = true) => ({
  board: "SuperMini", version: "1.4.0",
  utc_ms: 1767225600000, uptime_ms: 1000, running, time_pending: false,
  time_source: 'boot', time_error: 'ESP_OK', generation: 0, calibration_count: 0,
  wait_reason: 'none', resume_in_ms: 0,
  led: { pin: 8, on: false, duration_ms: value },
  gemini_trigger: { enabled: true, pin: 10, period_us: 100000, high_us: 1000,
    high: false, count: 6, pps_sequence: 1, pulse_index: 5, generation: 0 },
  pps: { sequence: 1, utc_ms: 1767225600000 },
  uart: { sequence: 1, tx_delay_us: 20000, last_sentence: '$GPRMC,TEST*00\r\n', count: 1,
    dropped: 0, queue_drops: 0, tx_errors: 0 },
  seeker_uart: { enabled: true, sequence: 1, sec: 1767225600, nsec: 0, tx_delay_us: 5000,
    last_sentence: '$GPZDA,000000.00,01,01,2026,00,00*60\r\n',
    count: 1, dropped: 0, queue_drops: 0, tx_errors: 0 },
  counters: { dropped: 0, queue_drops: 0, timer_faults: 0, tx_errors: 0, max_alarm_late_us: 0 },
  ap_applying: false, ap_error: 'ESP_OK'
});

function page() {
  const elements = new Map(), requests = [];
  function element(id) {
    if (!elements.has(id)) {
      assert(html.includes(`id="${id}"`), `DOM ID missing from HTML: ${id}`);
      let value = '';
      elements.set(id, {
        id, disabled: false, hidden: false, textContent: '', dataset: {}, listeners: {},
        get value() { return value; }, set value(v) { value = String(v); },
        classList: { toggle() {} }, setAttribute() {}, focus() {},
        addEventListener(name, callback) { this.listeners[name] = callback; },
        dispatchEvent(event) { return this.listeners[event.type]?.(event); }
      });
    }
    return elements.get(id);
  }
  const tabs = ['home', 'settings', 'help'].map(name => {
    const tab = element('tab-' + name); tab.dataset.tab = name; return tab;
  });
  const context = vm.createContext({
    document: { getElementById: element, querySelectorAll: () => tabs },
    location: { hash: '' }, SyncTime, TextEncoder, AbortSignal, Date,
    Event: class { constructor(type) { this.type = type; } },
    performance: { now: () => 0 }, addEventListener() {}, setTimeout() {}, setInterval() {},
    fetch(path, options) {
      return new Promise((resolve, reject) => requests.push({ path, options, resolve, reject, settled: false }));
    }
  });
  vm.runInContext(app, context);
  function pending(path) {
    const request = requests.find(r => !r.settled && r.path === path);
    assert(request, `No pending ${path}`); return request;
  }
  async function respond(request, data, code = 200) {
    if (typeof request === 'string') request = pending(request);
    request.settled = true;
    request.resolve({ ok: code >= 200 && code < 300, status: code, json: async () => data });
    await flush();
  }
  async function reject(request) {
    if (typeof request === 'string') request = pending(request);
    request.settled = true; request.reject(new TypeError('connection lost')); await flush();
  }
  function call(source) { return vm.runInContext(source, context); }
  function input(value) {
    element('led-duration').value = value;
    element('led-duration').listeners.input();
  }
  function submit() { return element('led-form').listeners.submit({ preventDefault() {} }); }
  return { element, requests, pending, respond, reject, call, input, submit };
}

async function ready(p, duration = 300) {
  assert.equal(p.element('save-led').disabled, true);
  await p.respond('/api/config', config(duration));
  await p.respond('/api/status', status(duration));
  // A successful status after the initial stale state refreshes configuration.
  if (p.requests.some(r => !r.settled && r.path === '/api/config'))
    await p.respond('/api/config', config(duration));
  p.call('tick()');
  assert.equal(p.element('led-duration').value, String(duration));
  assert.equal(p.element("board-name").textContent, "SuperMini");
  assert.equal(p.element("firmware-version").textContent, "v1.4.0");
  assert.equal(p.element('save-led').disabled, false);
}

(async () => {
  const p = page();
  await ready(p);
  const core = status();
  core.board = 'CORE';
  core.led.pin = 12;
  p.call('poll()'); await p.respond('/api/status', core);
  assert.equal(p.element('board-name').textContent, 'CORE');
  assert.match(p.element('led-state').textContent, /GPIO12/);
  assert.match(p.element('rmc').textContent, /^\$GPRMC/);
  assert.match(p.element('tx-detail').textContent, /20 ms · GPIO7/);
  assert.equal(p.element('tx-delay').textContent, '20.00');
  assert.match(p.element('seeker-packet').textContent, /^\$GPZDA,000000\.00,01,01,2026,00,00\*60\r\n$/);
  assert.match(p.element('seeker-detail').textContent, /2026-01-01.*00:00:00.* UTC/);
  assert.match(p.element('seeker-delay').textContent, /5\.00 ms · GPIO5/);
  assert.equal(p.element('sent-count').textContent, 2);
  assert.equal(p.element('gemini-mode').textContent, '10 Hz · 上升沿');
  assert.equal(p.element('gemini-count').textContent, 6);
  assert.match(p.element('gemini-detail').textContent, /PPS #1 · 本秒第 6\/10 次 · 时间版本 0/);
  assert.match(p.element('gemini-state').textContent, /GPIO10 · 周期 100 ms · 目标高电平 1 ms · 快照电平低/);
  for (const [wait, label] of [['drain', '等待当前输出结束'], ['time', '校时停发']]) {
    const paused = status(); paused.time_pending = true; paused.wait_reason = wait;
    paused.gemini_trigger.high = wait === 'drain';
    p.call('poll()'); await p.respond('/api/status', paused);
    assert.equal(p.element('gemini-mode').textContent, label);
    assert.match(p.element('gemini-state').textContent, wait === 'drain' ? /快照电平高/ : /快照电平低/);
    assert.equal(p.element('gemini-count').textContent, 6);
  }
  const ppsOnly = status();
  ppsOnly.seeker_uart = { ...ppsOnly.seeker_uart, enabled: false, sequence: 0, count: 0,
    last_sentence: '', sec: 0, nsec: 0, tx_delay_us: 0 };
  p.call('poll()'); await p.respond('/api/status', ppsOnly);
  assert.equal(p.element('seeker-mode').textContent, '仅 PPS');
  assert.equal(p.element('seeker-format').textContent, '时间包已关闭');
  assert.match(p.element('seeker-packet').textContent, /仅发送 PPS，不发送时间数据包/);
  assert.match(p.element('seeker-state').textContent, /仅 PPS/);
  assert.equal(p.element('sent-count').textContent, 1);
  assert.match(p.element('rmc').textContent, /^\$GPRMC/);
  const separate = status();
  separate.uart.count = 9; separate.uart.dropped = 2;
  separate.seeker_uart.count = 7; separate.seeker_uart.tx_errors = 1;
  p.call('poll()'); await p.respond('/api/status', separate);
  assert.equal(p.element('sent-count').textContent, 16);
  assert.match(p.element('mid360-state').textContent, /完整发送 9 · 丢弃 2/);
  assert.match(p.element('seeker-state').textContent, /完整发送 7.*发送异常 1/);
  assert.equal(p.element('seeker-mode').textContent, '9600 · GPZDA');
  p.call('loadConfig()');
  const beforeEdit = p.pending('/api/config');
  p.input('650');
  await p.respond(beforeEdit, config(100));
  assert.equal(p.element('led-duration').value, '650', 'late read must preserve unsaved input');

  p.call('loadConfig()');
  const beforeSave = p.pending('/api/config');
  p.input('400');
  const saving = p.submit();
  assert.equal(p.element('save-led').disabled, true);
  assert.equal(p.element('led-duration').disabled, true);
  p.call('loadConfig()');
  const duringSave = p.requests.find(r => !r.settled && r.path === '/api/config' && r !== beforeSave);
  await p.respond('/api/led', { led_duration_ms: 400, message: '已保存 400' });
  await saving;
  await p.respond(duringSave, config(200));
  await p.respond(beforeSave, config(100));
  assert.equal(p.element('led-duration').value, '400', 'old loads must not overwrite completed save');
  assert.equal(p.element('led-message').textContent, '已保存 400');
  assert.equal(p.call('wifiApplying'), false, 'LED save must not start AP apply flow');

  p.call('loadConfig()'); const older = p.pending('/api/config');
  p.call('loadConfig()'); const newer = p.requests.find(r => !r.settled && r.path === '/api/config' && r !== older);
  await p.respond(newer, config(700)); await p.respond(older, config(100));
  assert.equal(p.element('led-duration').value, '700', 'latest config request wins');

  p.input('450');
  const lostSave = p.submit();
  await p.reject('/api/led'); await lostSave;
  assert.match(p.element('led-message').textContent, /保存结果未确认/);
  p.call('poll()'); await p.respond('/api/status', status(450));
  await p.respond('/api/config', config(450));
  assert.match(p.element('led-message').textContent, /已回读确认/);
  assert.equal(p.element('led-duration').value, '450');
  assert.equal(p.call('ledDirty'), false);
  const retry = p.submit();
  assert.deepEqual(JSON.parse(p.pending('/api/led').options.body), { led_duration_ms: 450 });
  await p.respond('/api/led', { led_duration_ms: 450, message: '已保存' }); await retry;

  p.input('600'); const failedSave = p.submit();
  await p.respond('/api/led', { message: '保存失败，运行设置未更改' }, 500); await failedSave;
  assert.equal(p.element('led-message').textContent, '保存失败，运行设置未更改');
  assert.equal(p.element('led-duration').value, '600');
  assert.equal(p.call('ledUnconfirmed'), null);
  for (const value of ['', '-1', '1000', '0.5']) {
    p.input(value); const count = p.requests.length; await p.submit();
    assert.equal(p.requests.length, count); assert.match(p.element('led-message').textContent, /整数毫秒/);
  }
  p.call('poll()'); await p.respond('/api/status', status(450, false)); p.call('tick()');
  assert.equal(p.element('gemini-mode').textContent, '故障停发');
  assert.equal(p.element('save-led').disabled, false, 'faulted output still permits configuration');
  p.input('0'); const off = p.submit();
  await p.respond('/api/led', { led_duration_ms: 0, message: '重启后使用新时长' }); await off;
  assert.equal(p.element('led-duration').value, '0');

  const loading = page();
  await loading.reject('/api/config');
  assert.equal(loading.element('save-led').disabled, true);
  assert.equal(loading.element('led-duration').value, '', 'placeholder is not device state');
  await loading.respond('/api/status', status(999));
  assert.equal(loading.element('save-led').disabled, true);
  await loading.respond('/api/config', config(999)); loading.call('tick()');
  assert.equal(loading.element('save-led').disabled, false);
  assert.equal(loading.element('led-duration').value, '999');
  const timing = page(); await ready(timing);
  const boot = { ...status(), wait_reason: 'boot', resume_in_ms: 1 };
  timing.call('poll()'); await timing.respond('/api/status', boot); timing.call('tick()');
  assert.equal(timing.element('engine').textContent, '输出初始化中');
  assert.equal(timing.element('browser-time').disabled, false, 'initialization accepts calibration');
  timing.call('performance.now = () => 500; tick()');
  assert.equal(timing.element('engine').textContent, '输出初始化中');
  const calibrating = timing.element('browser-time').listeners.click();
  await timing.respond('/api/time', { message: '已接收：停发至少 10 秒' }, 202); await calibrating;
  assert.equal(timing.element('browser-time').disabled, true, 'accepted request disables controls before next poll');
  assert.equal(timing.element('manual-submit').disabled, true);
  const waiting = { ...status(), time_pending: true, wait_reason: 'time', resume_in_ms: 10600, generation: 1 };
  timing.call('poll()'); await timing.respond('/api/status', waiting); timing.call('tick()');
  assert.match(timing.element('engine').textContent, /校时停发.*10\.6 秒/);
  assert.match(timing.element('time-message').textContent, /已停发/);
  timing.call('performance.now = () => 2200; tick()');
  assert.equal(timing.element('browser-time').disabled, true);
  assert.match(timing.element('engine').textContent, /10\.6 秒/, 'offline countdown freezes');
  const resumed = { ...status(), generation: 1, calibration_count: 1, time_source: 'browser' };
  timing.call('poll()'); await timing.respond('/api/status', resumed); timing.call('tick()');
  assert.match(timing.element('engine').textContent, /引擎运行中/);
  assert.match(timing.element('time-message').textContent, /输出已恢复/);
  assert.equal(timing.element('browser-time').disabled, false);
  console.log('Three-output and LED page: Gemini status, calibration and faults; initialization status, calibration countdown, pending controls, recovery, save races and AP isolation passed.');
})().catch(error => { console.error(error); process.exitCode = 1; });
