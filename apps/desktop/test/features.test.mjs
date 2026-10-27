import { test } from 'node:test';
import assert from 'node:assert/strict';
import { decodeBmp, decodeRle565, encodeRle565 } from '../renderer/src/protocol/image.js';
import { capabilities, parseBode, parseIdn, parseLog, parseWave } from '../renderer/src/protocol/replies.js';
import { cmd } from '../renderer/src/protocol/commands.js';
import { measure } from '../renderer/src/scope/measure.js';
import { spectrum } from '../renderer/src/scope/fft.js';
import { MaskTester, checkMask, learnMask } from '../renderer/src/scope/mask.js';
import { toPwl } from '../renderer/src/scope/pwl.js';
import { Alarm, parseSi } from '../renderer/src/alarms.js';
import { parseScript, reportCsv, runScript } from '../renderer/src/testscript.js';
import { DemoFirmware, createDemoPort } from '../renderer/src/transport/demo.js';
import { Link } from '../renderer/src/transport/link.js';
import { Session } from '../renderer/src/session.js';
import { IDN, fakePort, fixture, sleep } from './helpers.mjs';

const text = (bytes) => new TextDecoder().decode(bytes);
const unblock = (bytes) => {
  const n = bytes[1] - 48;
  return bytes.subarray(2 + n, bytes.length - 1);
};

test('R565 screenshots: round trip, worst case, corruption', () => {
  const w = 40;
  const h = 30;
  const px = new Uint16Array(w * h);
  for (let i = 0; i < px.length; i++) px[i] = i % 97 < 60 ? 0x07e0 : (i * 2654435761) & 0xffff;
  px[px.length - 1] = 0xf800;
  const img = decodeRle565(encodeRle565(w, h, px));
  assert.equal(img.width, w);
  assert.deepEqual([...img.rgba.subarray(0, 4)], [0, 255, 0, 255]);
  assert.deepEqual([...img.rgba.subarray(img.rgba.length - 4)], [255, 0, 0, 255]);
  const enc = encodeRle565(w, h, px);
  assert.throws(() => decodeRle565(enc.subarray(0, enc.length - 1)), /corrupt/);
  assert.throws(() => decodeRle565(new Uint8Array(10)), /not an R565/);
  const flat = encodeRle565(320, 240, new Uint16Array(320 * 240));
  assert.equal(flat.length, 8 + 3 * 600);
});

test('BMP screenshots: firmware 16-bit and demo 24-bit', () => {
  // 2x1, bottom-up, RGB565 bit fields like src/screenshot.c
  const bmp = new Uint8Array(66 + 4);
  const dv = new DataView(bmp.buffer);
  bmp.set([0x42, 0x4d]);
  dv.setUint32(10, 66, true);
  dv.setInt32(18, 2, true);
  dv.setInt32(22, 1, true);
  dv.setUint16(28, 16, true);
  dv.setUint16(66, 0x001f, true);
  dv.setUint16(68, 0xffff, true);
  const img = decodeBmp(bmp);
  assert.deepEqual([...img.rgba], [0, 0, 255, 255, 255, 255, 255, 255]);
  assert.throws(() => decodeBmp(new Uint8Array(10)), /not a BMP/);
});

test('u8 capability, and the new replies', () => {
  assert.equal(capabilities(parseIdn(IDN)).u8, false);
  assert.equal(capabilities(parseIdn('OpenScope,F2C23T,HW4.0,v2026.10.1-u8')).u8, true);
  const f = fixture();
  assert.deepEqual(parseLog(f['LOG?']), { active: false, intervalS: 1, samples: 0, files: 0 });
  assert.equal(parseLog('ERR x'), null);
  assert.equal(cmd.logStart(0.2), 'LOG:START 1');
  assert.equal(cmd.genAmp(2.25), 'GEN:AMP 2.3');
  const fw = new DemoFirmware({ now: () => 0 });
  assert.equal(parseBode(text(unblock(fw.execute('BODE?')))).length, 40);
  assert.equal(parseBode('nonsense'), null);
});

test('waveforms: demo capture, measurements, spectrum, PWL', () => {
  const fw = new DemoFirmware({ now: () => 0 });
  assert.match(fw.execute('WAVE?'), /^ERR/);
  fw.execute('SCREEN SCOPE');
  fw.execute('GEN:FREQ 2k');
  fw.execute('GEN:AMP 2.0');
  fw.execute('GEN:OUT ON');
  const w = parseWave(text(unblock(fw.execute('WAVE?'))));
  assert.equal(w.ch1.length, 2048);
  assert.equal(w.vdivMv[1], 1000);
  const m = measure(w.ch1, w.sampleNs);
  assert.ok(Math.abs(m.vpp - 2000) < 40, `vpp ${m.vpp}`);
  assert.ok(Math.abs(m.rms - 707) < 15, `rms ${m.rms}`);
  assert.ok(Math.abs(m.freqHz - 2000) < 20, `f ${m.freqHz}`);
  const sq = measure(w.ch2, w.sampleNs);
  assert.ok(Math.abs(sq.freqHz - 1000) < 10 && Math.abs(sq.duty - 50) < 3);
  const sp = spectrum(w.ch1, w.sampleNs);
  assert.ok(Math.abs(sp.peak.hz - 2000) <= 2 * sp.binHz, `peak ${sp.peak.hz}`);
  assert.ok(Math.abs(sp.peak.db - 0) < 1.5, `dBV ${sp.peak.db}`);   // 1 V amplitude
  const pwl = toPwl(w.ch1.subarray(0, 3), 20).split('\n');
  assert.equal(pwl[1], '0.000000e+0 ' + (w.ch1[0] / 1000).toFixed(4));
  assert.ok(pwl[2].startsWith('2.000000e-8 '));
  assert.equal(measure([], 1), null);
  assert.equal(measure([5, 5, 5], 1).freqHz, null);
});

test('pass/fail mask', () => {
  const ref = Array.from({ length: 200 }, (_, i) => 1000 * Math.sin(i / 10));
  const mask = learnMask(ref, { tolMv: 50, slack: 1 });
  assert.ok(checkMask(mask, ref.map((v) => v + 30)).pass);
  const glitch = ref.slice();
  glitch[120] += 400;
  const r = checkMask(mask, glitch);
  assert.equal(r.pass, false);
  assert.equal(r.first, 120);
  const t = new MaskTester();
  assert.equal(t.check(ref), null);
  t.learn(ref, { tolMv: 50 });
  t.check(ref);
  t.check(glitch);
  assert.equal(t.passed, 1);
  assert.equal(t.failed, 1);
});

test('alarms with hysteresis', () => {
  assert.equal(parseSi('4.7k'), 4700);
  assert.equal(parseSi('10m'), 0.01);
  assert.equal(parseSi('2,5'), 2.5);
  assert.equal(parseSi('1µ'), 1e-6);
  assert.equal(parseSi('abc'), null);
  const a = new Alarm();
  a.configure({ enabled: true, low: 4.9, high: 5.1, hysteresisPct: 1, base: 'V' });
  const s = (v) => ({ v, base: 'V' });
  assert.equal(a.update(s(5.0)), null);
  assert.equal(a.update(s(5.2)), 'high');
  assert.equal(a.update(s(5.07)), null);         // within the hysteresis band
  assert.equal(a.update(s(5.0)), 'ok');
  assert.equal(a.update(s(4.8)), 'low');
  assert.equal(a.update(s(5.3)), 'high');        // jumps straight across
  assert.equal(a.update({ v: 100, base: 'Ω' }), 'ok');   // another quantity: no alarm
  a.configure({ enabled: false });
  assert.equal(a.update(s(9)), null);
});

test('test scripts: parsing', () => {
  const { steps, errors } = parseScript(`
    # rail check
    mode dcv
    wait 1s
    expect 4.9..5.1 V
    expect 5 ±2% V within 2s
    expect 4700m..5200m v
    expect 10k ±1% Ω
    expect OPEN
    gen freq 1k
    gen out on
    key f1 long
    send SCOPE:RUN   # comment
    note "board 17"
    bogus
    mode XYZ
    expect 5..4 V
  `);
  assert.deepEqual(errors.map((e) => e.line), [15, 16, 17]);
  assert.equal(steps[0].command, 'MEAS:MODE DCV');
  assert.equal(steps[1].ms, 1000);
  assert.deepEqual([steps[2].lo, steps[2].hi, steps[2].base], [4.9, 5.1, 'V']);
  assert.ok(Math.abs(steps[3].lo - 4.9) < 1e-9 && steps[3].within === 2000);
  assert.ok(Math.abs(steps[4].lo - 4.7) < 1e-9);
  assert.deepEqual([steps[5].lo, steps[5].hi, steps[5].base], [9900, 10100, 'Ω']);
  assert.equal(steps[6].text, 'OPEN');
  assert.equal(steps[9].command, 'KEY F1 LONG');
  assert.equal(steps[10].command, 'SCOPE:RUN');
  assert.equal(steps[11].text, 'board 17');
});

test('test scripts: running against a meter', async () => {
  const { steps } = parseScript('mode DCV\nexpect 4.9..5.1 V within 200ms\nexpect 11..13 V within 100ms\nsend BAD\nnote never');
  const sent = [];
  const readings = [{ value: '5.002', v: 5.002, base: 'V' }];
  const ctx = {
    send: async (c) => {
      sent.push(c);
      if (c === 'BAD') throw new Error('unknown command, try HELP');
      return 'OK';
    },
    nextReading: async () => {
      await sleep(5);
      return readings[0];
    },
    sleep,
  };
  const seen = [];
  const res = await runScript(steps, ctx, (r) => seen.push(r.status));
  assert.deepEqual(seen, ['done', 'pass', 'fail', 'error']);   // stops at the error
  assert.equal(res.passed, 1);
  assert.equal(res.failed, 2);
  assert.match(res.results[2].detail, /^5\.002 V \(11\.\.13 V\)$/);
  assert.deepEqual(sent, ['MEAS:MODE DCV', 'BAD']);
  const csv = reportCsv(res.results, { board: '17' });
  assert.ok(csv.includes('# board: 17') && csv.includes('3,"expect 11..13 V within 100ms",fail,'));
});

test('stream lines never take the place of replies or blocks', async () => {
  const port = fakePort((l) => {
    if (l === '*IDN?') return `${IDN}\n`;
    if (l === 'SCREENSHOT?') return '=2.0;V;DCV;;;;;;0;DMM\n#13abc\n';
    return `=1.0;V;DCV;;;;;;0;DMM\n${l.toLowerCase()}\n`;
  });
  const link = new Link(port, { lineTimeoutMs: 100, blockIdleMs: 100, quietMs: 20 });
  const stream = [];
  link.onstream = (line) => stream.push(line);
  await link.open();
  assert.equal(await link.cmd('SCREEN?'), 'screen?');
  assert.deepEqual([...(await link.cmd('SCREENSHOT?', { binary: true }))], [97, 98, 99]);
  port.push('=3.0;V;DCV;;;;;;0;DMM\n');   // unsolicited, nobody waiting
  await sleep(20);
  assert.deepEqual(stream.map((l) => l[0]), ['1', '2', '3']);
  await link.close();
});

test('the u8 demo pushes readings; the generator and the logger answer', async () => {
  const s = new Session({ demoPort: () => createDemoPort(), pollMs: 20, linkOptions: { quietMs: 10 } });
  const readings = [];
  s.on('reading', (r) => readings.push(r));
  assert.equal(await s.connect(), true);
  assert.ok(s.caps.u8 && s.streaming);
  await sleep(800);
  assert.ok(readings.length >= 2, `readings ${readings.length}`);
  await s.send(cmd.genFreq(5000));
  await s.send(cmd.genWave('SQUARE'));
  const g = await s.gen();
  assert.equal(g.freqHz, 5000);
  assert.equal(g.wave, 'SQUARE');
  await assert.rejects(s.send(cmd.genAmp(9)), /out of range/);
  const log = await s.deviceLog('start', 2);
  assert.ok(log.active && log.intervalS === 2);
  assert.equal((await s.deviceLog('stop')).files, 1);
  await s.send('SCREEN SCOPE');
  const w = await s.wave();
  assert.equal(w.ch1.length, 2048);
  assert.equal((await s.bode()).points.length, 40);
  await s.disconnect();
});
