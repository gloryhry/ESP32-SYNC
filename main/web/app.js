'use strict';
const $ = id => document.getElementById(id);
let snapshot = null, receivedAt = 0, stale = true, configLoaded = false;
let wifiApplying = false, timeBusy = false;
let wifiApplyStarted = 0, lastCalibrationCount = null;
let configRequest = 0, configLoads = 0;
let ledLoaded = false, ledBusy = false, ledDirty = false, ledRevision = 0;
let ledNeedsRead = true, ledUnconfirmed = null;
const sourceNames = { boot: '未校时 · 固定模拟起点', browser: '浏览器校时', manual: '手动设置' };

async function api(path, body) {
  const response = await fetch(path, { cache: 'no-store', signal: AbortSignal.timeout(2500),
    ...(body === undefined ? {} : { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) }) });
  const result = await response.json();
  if (!response.ok) {
    const error = new Error(result.message || `请求失败 (${response.status})`);
    error.status = response.status;
    throw error;
  }
  return result;
}
function message(id, text, error = false) {
  $(id).textContent = text;
  $(id).classList.toggle('error', error);
}
function selectTab(name) {
  if (!['home', 'settings', 'help'].includes(name)) name = 'home';
  for (const button of document.querySelectorAll('[data-tab]')) {
    const selected = button.dataset.tab === name;
    button.setAttribute('aria-selected', selected);
    button.tabIndex = selected ? 0 : -1;
    $(button.dataset.tab).hidden = !selected;
  }
  if (name === 'settings' && !configLoaded) loadConfig();
}
document.querySelectorAll('[data-tab]').forEach(button => {
  button.addEventListener('click', () => { location.hash = button.dataset.tab; });
  button.addEventListener('keydown', event => {
    const names = ['home', 'settings', 'help'];
    if (event.key !== 'ArrowLeft' && event.key !== 'ArrowRight') return;
    event.preventDefault();
    const index = (names.indexOf(button.dataset.tab) + (event.key === 'ArrowRight' ? 1 : 2)) % 3;
    location.hash = names[index]; $('tab-' + names[index]).focus();
  });
});
addEventListener('hashchange', () => selectTab(location.hash.slice(1)));
selectTab(location.hash.slice(1));

async function loadConfig() {
  const request = ++configRequest;
  const revision = ledRevision;
  ++configLoads;
  try {
    const c = await api('/api/config');
    if (request !== configRequest) return;
    $('ssid').value = c.ssid;
    $('password-state').textContent = c.password_set ? '当前已设置密码，密码不会从设备回传。' : '当前为开放网络，无密码。';
    configLoaded = true;
    if (!Number.isInteger(c.led_duration_ms) || c.led_duration_ms < 0 || c.led_duration_ms > 999)
      throw new Error('设备返回的指示灯时长无效');
    // An earlier read must not overwrite an edit or a completed save.
    if (revision === ledRevision && !ledBusy) {
      ledLoaded = true;
      ledNeedsRead = false;
      if (!ledDirty) $('led-duration').value = c.led_duration_ms;
      if (ledUnconfirmed !== null) {
        const same = c.led_duration_ms === ledUnconfirmed;
        if (same && Number($('led-duration').value) === c.led_duration_ms) ledDirty = false;
        message('led-message', same ? `已回读确认：设备当前时长为 ${c.led_duration_ms} 毫秒。` :
          `已回读：设备当前时长为 ${c.led_duration_ms} 毫秒，与上次提交的 ${ledUnconfirmed} 毫秒不同，请检查后重试。`, !same);
        ledUnconfirmed = null;
      } else if (!ledDirty) message('led-message', '已读取设备设置。');
    }
  } catch (e) {
    if (request === configRequest) {
      message('wifi-message', '配置读取失败：' + e.message, true);
      if (!ledLoaded) message('led-message', '配置读取失败，连接恢复后将自动重试。', true);
    }
  } finally {
    --configLoads;
    updateLedControls();
  }
}

function updateLedControls() {
  $('led-duration').disabled = !ledLoaded || ledBusy;
  $('save-led').disabled = !ledLoaded || ledBusy || stale;
}
$('led-duration').addEventListener('input', () => {
  ledDirty = true;
  ++ledRevision;
});
$('led-form').addEventListener('submit', async event => {
  event.preventDefault();
  if (!ledLoaded || ledBusy || stale) return;
  const text = $('led-duration').value.trim();
  const duration = Number(text);
  if (!text || !Number.isInteger(duration) || duration < 0 || duration > 999) {
    message('led-message', '请输入 0–999 的整数毫秒，0 表示关闭。', true);
    return;
  }
  ledBusy = true;
  ledUnconfirmed = null;
  ++ledRevision;
  updateLedControls();
  try {
    const result = await api('/api/led', { led_duration_ms: duration });
    if (result.led_duration_ms !== duration) throw new Error('设备保存结果需要重新确认');
    ++ledRevision;
    ledDirty = false;
    ledNeedsRead = false;
    $('led-duration').value = result.led_duration_ms;
    message('led-message', result.message);
  } catch (e) {
    ++ledRevision;
    if (e.status) message('led-message', e.message, true);
    else {
      ledUnconfirmed = duration;
      ledNeedsRead = true;
      message('led-message', '保存结果未确认；连接恢复后将回读设备设置，也可重试相同数值。', true);
    }
  } finally {
    ledBusy = false;
    updateLedControls();
  }
});
$('password-action').addEventListener('change', () => {
  const replace = $('password-action').value === 'replace';
  $('password-row').hidden = !replace;
  $('password').required = replace;
  if (!replace) $('password').value = '';
});
$('wifi-form').addEventListener('submit', async event => {
  event.preventDefault();
  $('save-wifi').disabled = true;
  try {
    const ssid = $('ssid').value;
    if (!ssid || new TextEncoder().encode(ssid).length > 32 || /[\x00-\x1f\x7f]/.test(ssid))
      throw new Error('Wi-Fi 名称需为 1–32 字节，不能含控制字符');
    const action = $('password-action').value;
    const body = { ssid, password_action: action };
    if (action === 'replace') {
      body.password = $('password').value;
      if (!/^[\x20-\x7e]{8,63}$/.test(body.password)) throw new Error('密码需为 8–63 个可打印 ASCII 字符');
    }
    const result = await api('/api/config', body);
    message('wifi-message', result.message);
    $('password').value = '';
    $('password-action').value = 'keep'; $('password-action').dispatchEvent(new Event('change'));
    configLoaded = false;
    wifiApplying = true;
    wifiApplyStarted = performance.now();
  } catch (e) { message('wifi-message', e.message, true); }
  finally { $('save-wifi').disabled = wifiApplying; }
});

async function setTime(utcMs, source) {
  if (timeBusy) return;
  timeBusy = true; $('browser-time').disabled = true; $('manual-submit').disabled = true;
  try {
    if (utcMs < SyncTime.MIN || utcMs > SyncTime.MAX) throw new Error('UTC 日期必须在 2000–2099 年之间');
    const result = await api('/api/time', { utc_ms: utcMs, source });
    if (snapshot) snapshot = { ...snapshot, time_pending: true, wait_reason: 'drain', resume_in_ms: 0 };
    message('time-message', result.message);
  } catch (e) { message('time-message', e.message, true); }
  finally { timeBusy = false; updateTimeButtons(); }
}
function updateTimeButtons() {
  const disabled = timeBusy || stale || !snapshot?.running || snapshot?.time_pending;
  $('browser-time').disabled = disabled; $('manual-submit').disabled = disabled;
}
$('browser-time').addEventListener('click', () => setTime(Date.now(), 'browser'));
$('time-form').addEventListener('submit', event => {
  event.preventDefault();
  try { setTime(SyncTime.parseUtc8($('manual-time').value), 'manual'); }
  catch (e) { message('time-message', e.message, true); }
});
$('manual-time').value = SyncTime.format(Date.now(), 8).slice(0, 19).replace(' ', 'T');

function render(s) {
  if (s.time_error && s.time_error !== 'ESP_OK')
    message('time-message', '校时未生效：时间越界或输出已停止（' + s.time_error + '）', true);
  else if (lastCalibrationCount !== null && s.calibration_count > lastCalibrationCount)
    message('time-message', '三路校时已统一生效，同步输出已恢复。');
  else if (s.time_pending)
    message('time-message', s.wait_reason === 'time' ?
      '已停发，等待至少 10 秒后于新 UTC 整秒恢复；时间继续推进。' : '正在完整结束当前脉冲和已启用的报文输出，随后停发至少 10 秒。');
  lastCalibrationCount = s.calibration_count;
  $('source').textContent = sourceNames[s.time_source] || s.time_source;
  renderEngine(s);
  $('calibration').textContent = `校时 ${s.calibration_count} 次 · 时间版本 ${s.generation}`;
  $('pps-sequence').textContent = '#' + s.pps.sequence;
  $('pps-time').textContent = s.pps.sequence ? SyncTime.format(s.pps.utc_ms) + ' UTC' : '等待首次 PPS';
  $('tx-delay').textContent = s.uart.sequence ? (s.uart.tx_delay_us / 1000).toFixed(2) : '—';
  $('rmc').textContent = s.uart.last_sentence || '等待报文…';
  $('tx-detail').textContent = `报文 #${s.uart.sequence} · 目标沿后 20 ms · GPIO7`;
  const seeker = s.seeker_uart;
  const seekerEnabled = seeker.enabled !== false;
  $('seeker-mode').textContent = seekerEnabled ? '9600 · GPZDA' : '仅 PPS';
  $('seeker-format').textContent = seekerEnabled ? '9600 · 8N1 · 38 字节' : '时间包已关闭';
  $('seeker-packet').textContent = seekerEnabled ? (seeker.last_sentence || '等待时间包…') : '仅发送 PPS，不发送时间数据包';
  $('seeker-detail').textContent = !seekerEnabled ? 'PPS GPIO4 · GPIO5 无时间数据输出' : seeker.sequence ?
    `报文 #${seeker.sequence} · ${SyncTime.format(seeker.sec * 1000)} UTC` : '等待首次 Seeker 时间包';
  $('seeker-delay').textContent = !seekerEnabled ? '时间包已关闭' : seeker.sequence ? `提交延迟 ${(seeker.tx_delay_us / 1000).toFixed(2)} ms · GPIO5` : '提交延迟 —';
  $('seeker-state').textContent = seekerEnabled ? `第一路：完整发送 ${seeker.count} · 丢弃 ${seeker.dropped} · 队列丢弃 ${seeker.queue_drops} · 发送异常 ${seeker.tx_errors}` : '第一路：仅 PPS，时间包发送已关闭';
  $('mid360-state').textContent = `第二路：完整发送 ${s.uart.count} · 丢弃 ${s.uart.dropped} · 队列丢弃 ${s.uart.queue_drops} · 发送异常 ${s.uart.tx_errors}`;
  const gemini = s.gemini_trigger;
  $('gemini-mode').textContent = !gemini ? '等待读取' : !s.running ? '故障停发' :
    s.time_pending ? (s.wait_reason === 'time' ? '校时停发' : '等待当前输出结束') : '10 Hz · 上升沿';
  $('gemini-count').textContent = gemini ? gemini.count : '—';
  $('gemini-detail').textContent = gemini?.count ?
    `PPS #${gemini.pps_sequence} · 本秒第 ${gemini.pulse_index + 1}/10 次 · 时间版本 ${gemini.generation}` : '等待首次触发';
  $('gemini-state').textContent = gemini ?
    `GPIO${gemini.pin} · 周期 ${gemini.period_us / 1000} ms · 目标高电平 ${gemini.high_us / 1000} ms · 快照电平${gemini.high ? '高' : '低'}` : '等待第三路状态…';
  $('sent-count').textContent = s.uart.count + seeker.count;
  $('drop-count').textContent = s.counters.dropped;
  $('timer-errors').textContent = s.counters.timer_faults;
  $('tx-errors').textContent = s.counters.tx_errors;
  $('diagnostics').textContent = `最长定时器响应延迟 ${s.counters.max_alarm_late_us} µs · 队列丢弃 ${s.counters.queue_drops} · 运行 ${Math.floor(s.uptime_ms / 1000)} 秒。状态来自发送端软件，不代表接收设备已锁定。`;
  $("board-name").textContent = s.board || "—";
  $("firmware-version").textContent = s.version ? "v" + s.version : "—";
  $('led-state').textContent = `设备快照：GPIO${s.led.pin} 指示灯${s.led.on ? '亮' : '灭'} · 已设置 ${s.led.duration_ms} 毫秒${s.running ? '' : ' · 同步输出已停止，保存的设置将在重启后使用'}。`;
  if (wifiApplying && !s.ap_applying && performance.now() - wifiApplyStarted > 1800) {
    wifiApplying = false; $('save-wifi').disabled = false;
    message('wifi-message', s.ap_error === 'ESP_OK' ? 'Wi-Fi 配置已应用，连接已恢复。' : 'AP 更新失败，已尝试恢复旧配置：' + s.ap_error, s.ap_error !== 'ESP_OK');
    loadConfig();
  }
}
function renderEngine(s, elapsed = 0) {
  const remaining = Math.max(0, (s.resume_in_ms || 0) - elapsed);
  const countdown = remaining > 0 ? `剩余约 ${(remaining / 1000).toFixed(1)} 秒` : '等待 PPS 上升沿';
  $('engine').textContent = !s.running ? '输出已停止 · 请检查异常计数并重启' :
    s.wait_reason === 'boot' ? '输出初始化中' :
    s.wait_reason === 'time' ? `校时停发 · ${countdown}` :
    s.time_pending ? '正在完整结束当前脉冲和已启用的报文输出' : '三路同步引擎运行中';
}
async function poll() {
  try {
    const s = await api('/api/status');
    const reconnecting = stale;
    snapshot = s; receivedAt = performance.now(); stale = false;
    render(s);
    if ((reconnecting || ledNeedsRead || !ledLoaded) && !configLoads && !ledBusy) loadConfig();
  } catch (_) { stale = true; }
  finally { setTimeout(poll, 250); }
}
function tick() {
  stale = stale || !snapshot || performance.now() - receivedAt > 1500;
  $('offline').hidden = !stale;
  $('connection').textContent = stale ? '连接中断' : '设备在线';
  $('connection').className = 'badge ' + (stale ? 'bad' : 'good');
  if (snapshot) {
    const elapsed = stale || !snapshot.running ? 0 : performance.now() - receivedAt;
    const now = snapshot.utc_ms + elapsed;
    $('clock-utc').textContent = SyncTime.format(Math.floor(now));
    $('clock-local').textContent = 'UTC+8 ' + SyncTime.format(Math.floor(now), 8);
    renderEngine(snapshot, elapsed);
  }
  updateTimeButtons();
  updateLedControls();
}
loadConfig(); poll(); tick(); setInterval(tick, 50);
