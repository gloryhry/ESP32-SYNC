const assert = require('node:assert/strict');
const { parseUtc8, format, MIN, MAX } = require('../main/web/time.js');
assert.equal(parseUtc8('2026-01-01T08:00:00'), Date.UTC(2026, 0, 1));
assert.equal(parseUtc8('2026-01-01T00:00:00'), Date.UTC(2025, 11, 31, 16));
assert.equal(parseUtc8('2024-02-29T08:00:00'), Date.UTC(2024, 1, 29));
assert.equal(parseUtc8('2000-01-01T08:00:00'), MIN);
assert.equal(parseUtc8('2100-01-01T07:59:59'), MAX - 999);
for (const text of ['2025-02-29T08:00:00', '2024-04-31T08:00:00', '2026-13-01T08:00:00',
  '2026-01-01T24:00:00', '2000-01-01T07:59:59', '2100-01-01T08:00:00', '', 'NaN']) {
  assert.throws(() => parseUtc8(text), text);
}
assert.equal(format(Date.UTC(2026, 0, 1), 8), '2026-01-01 08:00:00.000');
console.log('Browser time: UTC+8, leap days, range and invalid input passed.');
