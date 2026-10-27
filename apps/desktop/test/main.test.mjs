import { test } from 'node:test';
import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import { readFileSync, readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';

const require = createRequire(import.meta.url);
const { createApiServer, metrics } = require('../main/api.js');
const { inspectImage, flashScript, shellQuote } = require('../main/firmware.js');

const state = {
  connected: true,
  reading: { t: 1, value: '12.345', unit: 'V', mode: 'DCV', v: 12.345, base: 'V', flags: {} },
  system: { batteryPct: 80, batteryMv: 3950, loadPct: 30 },
  screen: 'DMM',
};

async function withServer(opts, fn) {
  const commands = [];
  const api = createApiServer({ getState: () => state, runCommand: async (c) => (commands.push(c), 'OK') });
  const info = await api.start(0, opts);
  try {
    await fn(info, commands, api);
  } finally {
    await api.stop();
  }
}

test('API: readings, metrics, events, host check', async () => {
  await withServer({}, async ({ url }, _c, api) => {
    const r = await (await fetch(`${url}/api/reading`)).json();
    assert.equal(r.reading.v, 12.345);
    const m = await (await fetch(`${url}/metrics`)).text();
    assert.match(m, /openscope_reading\{unit="V",mode="DCV"\} 12\.345/);
    assert.match(m, /openscope_battery_percent 80/);
    // a page served from another name that resolves to 127.0.0.1
    const port = new URL(url).port;
    const res = await new Promise((resolve) => {
      require('http').get({ host: '127.0.0.1', port, path: '/api/state', headers: { Host: 'evil.example:80' } }, resolve);
    });
    assert.equal(res.statusCode, 403);
    res.resume();
    // SSE
    const ac = new AbortController();
    const ev = await fetch(`${url}/api/events`, { signal: ac.signal });
    const reader = ev.body.getReader();
    await reader.read();   // the ": openscope" comment
    api.broadcast({ v: 1.5 });
    const { value } = await reader.read();
    assert.match(new TextDecoder().decode(value), /event: reading\ndata: \{"v":1\.5\}/);
    ac.abort();
  });
});

test('API: commands need control enabled and the token', async () => {
  await withServer({}, async ({ url }) => {
    const r = await fetch(`${url}/api/command`, { method: 'POST', body: '{"command":"KEY OK"}', headers: { 'Content-Type': 'application/json' } });
    assert.equal(r.status, 403);
  });
  await withServer({ allowControl: true }, async ({ url, token }, commands) => {
    const post = (body, auth = token, type = 'application/json') => fetch(`${url}/api/command`, {
      method: 'POST', body, headers: { 'Content-Type': type, Authorization: `Bearer ${auth}` },
    });
    assert.equal((await post('{"command":"MEAS:MODE DCV"}', 'wrong')).status, 401);
    assert.equal((await post('{"command":"MEAS:MODE DCV"}', token, 'text/plain')).status, 415);
    assert.equal((await post('{"command":"A\\nB"}')).status, 400);
    assert.equal((await post('{"command":"BOOTLOADER CONFIRM"}')).status, 403);
    const ok = await post('{"command":"MEAS:MODE DCV"}');
    assert.deepEqual(await ok.json(), { reply: 'OK' });
    assert.deepEqual(commands, ['MEAS:MODE DCV']);
  });
});

test('metrics without a reading', () => {
  assert.match(metrics({ connected: false, reading: null }), /openscope_connected 0\n$/);
});

test('firmware images are checked before flashing', () => {
  const dist = fileURLToPath(new URL('../../../dist/', import.meta.url));
  const images = readdirSync(dist).filter((f) => f.endsWith('.bin'));
  for (const f of images) {
    const info = inspectImage(readFileSync(dist + f));
    assert.ok(info.ok, `${f}: ${info.error}`);
    assert.equal(info.hw === 'HW4.0', f.includes('HW4.0'), f);
    assert.match(info.version, /^v\d{4}\./);
  }
  assert.equal(inspectImage(Buffer.alloc(10)).ok, false);
  const junk = Buffer.alloc(4096);
  junk.writeUInt32LE(0x12345678, 0);
  assert.match(inspectImage(junk).error, /stack pointer/);
  junk.writeUInt32LE(0x20036000, 0);
  junk.writeUInt32LE(0x08000101, 4);   // into the bootloader
  assert.match(inspectImage(junk).error, /outside/);
  assert.equal(shellQuote("it's"), `'it'\\''s'`);
  assert.match(flashScript('/repo', "/tmp/a b'.bin"), /flash_macos\.py --wait 600 '\/tmp\/a b'\\''\.bin'/);
});
