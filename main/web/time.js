(function (root) {
  'use strict';
  const MIN = 946684800000, MAX = 4102444799999;
  function parseUtc8(value) {
    const m = /^(\d{4})-(\d{2})-(\d{2})T(\d{2}):(\d{2})(?::(\d{2}))?$/.exec(value);
    if (!m) throw new Error('请输入完整日期和时间');
    const [year, month, day, hour, minute, second] = m.slice(1).map(v => Number(v || 0));
    const local = Date.UTC(year, month - 1, day, hour, minute, second);
    const d = new Date(local);
    if (d.getUTCFullYear() !== year || d.getUTCMonth() !== month - 1 ||
        d.getUTCDate() !== day || d.getUTCHours() !== hour || d.getUTCMinutes() !== minute || d.getUTCSeconds() !== second)
      throw new Error('日期或时间无效');
    const utc = local - 8 * 3600000;
    if (utc < MIN || utc > MAX) throw new Error('UTC 日期必须在 2000–2099 年之间');
    return utc;
  }
  function format(value, offsetHours = 0) {
    return new Date(value + offsetHours * 3600000).toISOString().replace('T', ' ').replace('Z', '');
  }
  const api = { parseUtc8, format, MIN, MAX };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.SyncTime = api;
})(typeof globalThis !== 'undefined' ? globalThis : this);
