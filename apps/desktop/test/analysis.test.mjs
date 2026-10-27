import { test } from 'node:test';
import assert from 'node:assert/strict';
import {
  autoBaud, decodeI2c, decodeSpi, decodeUart, digitize, frameLabel, framesCsv, framesText, synthI2c, synthSpi, synthUart,
} from '../renderer/src/scope/decode.js';
import { powerAnalysis } from '../renderer/src/scope/power.js';
import { niceRange, viKind, viSummary, xyPairs } from '../renderer/src/scope/vi.js';
import { RefStore } from '../renderer/src/scope/ref.js';
import { fromCsv, fromPwl, parseSpiceNumber, periodOf, resample, toArbBytes, toPwl } from '../renderer/src/scope/pwl.js';
import { ARB_CHUNK, MAX_LINE, arbUpload, checkCommand, cmd } from '../renderer/src/protocol/commands.js';
import { capabilities, parseArb, parseIdn } from '../renderer/src/protocol/replies.js';
import { allanDeviation, drift, histogram, linearFit, medianStep } from '../renderer/src/stats.js';
import { BatteryTest, batteryCsv, hms } from '../renderer/src/battery.js';
import { servoSettings, sweepPulse } from '../renderer/src/servo.js';
import { DemoFirmware, createDemoPort } from '../renderer/src/transport/demo.js';
import { Session } from '../renderer/src/session.js';
import { parseWave } from '../renderer/src/protocol/replies.js';

const bytesOf = (s) => [...new TextEncoder().encode(s)];
const noisy = (a, amp = 60, seed = 1) => {
  let x = seed;
  return a.map((v) => {
    x = (x * 1103515245 + 12345) % 2147483648;
    return v + ((x / 2147483648) - 0.5) * 2 * amp;
  });
};

// ---------------------------------------------------------------- decoders

test('digitize: threshold, hysteresis and a flat line', () => {
  const lv = digitize(Float64Array.from([0, 3300, 1700, 1600, 0, 1700, 3000]));
  assert.deepEqual([...lv], [0, 1, 1, 1, 0, 0, 1]);   // 1600 / 1700 are inside the band: no change
  assert.equal(digitize(new Float64Array(50).fill(1200)), null);
});

test('UART: bytes, auto baud, noise, inversion, parity and framing errors', () => {
  const text = 'Hi\r\n';
  const n = 2048;
  const w = synthUart(bytesOf(text), { baud: 115200, sampleNs: 1000, n });
  const r = decodeUart(noisy(w), 1000);
  assert.equal(r.baud, 115200);
  assert.deepEqual(r.frames.map((f) => f.value), bytesOf(text));
  assert.ok(r.frames.every((f) => !f.error));
  assert.equal(framesText(r.frames), 'Hi\\r\\n');
  assert.equal(autoBaud(digitize(w), 1000), 115200);
  // idle-low line, decoded with `invert`
  const inv = w.map((v) => 3300 - v);
  assert.deepEqual(decodeUart(inv, 1000, { invert: true, baud: 115200 }).frames.map((f) => f.value), bytesOf(text));
  // a frame cut by the end of the capture is not reported
  const cut = synthUart(bytesOf('AB'), { baud: 115200, sampleNs: 1000, n: 120 });
  assert.deepEqual(decodeUart(cut, 1000, { baud: 115200 }).frames.map((f) => f.value), [0x41]);
  // framing error: the stop bit held low
  const bad = synthUart([0x55], { baud: 9600, sampleNs: 2000, n: 2048 });
  const bit = 1e9 / 9600 / 2000;
  for (let i = Math.round(2 * bit + 9 * bit); i < Math.round(2 * bit + 10 * bit); i++) bad[i] = 0;
  assert.equal(decodeUart(bad, 2000, { baud: 9600 }).frames[0].error, 'framing');
  // even parity: 0x55 has four ones -> parity bit 0
  const par = new Float64Array(2048).fill(3300);
  const bits = [0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1];   // start, 0x55 LSB first, parity 1 (wrong for even), stop
  bits.forEach((b, k) => {
    for (let i = 20 + k * 20; i < 40 + k * 20; i++) par[i] = b ? 3300 : 0;
  });
  const pr = decodeUart(par, 1000, { baud: 50000, parity: 'even' });
  assert.equal(pr.frames[0].value, 0x55);
  assert.equal(pr.frames[0].error, 'parity');
  assert.equal(decodeUart(par, 1000, { baud: 50000, parity: 'odd' }).frames[0].error, '');
  assert.deepEqual(decodeUart(new Float64Array(100), 1000).frames, []);
});

test('I2C: start, address, R/W, data, ACK/NACK, stop', () => {
  const { scl, sda } = synthI2c({ addr: 0x48, rw: 0, bytes: [0x01, 0xa5], nack: [1], bitSamples: 20, n: 1200 });
  const { frames } = decodeI2c(noisy(scl, 40), noisy(sda, 40, 7));
  assert.deepEqual(frames.map((f) => f.kind), ['start', 'addr', 'data', 'data', 'stop']);
  assert.equal(frames[1].value, 0x48);
  assert.equal(frames[1].rw, 'W');
  assert.equal(frames[1].ack, true);
  assert.deepEqual([frames[2].value, frames[3].value], [0x01, 0xa5]);
  assert.equal(frames[3].ack, false);
  assert.equal(frameLabel(frames[1]), '@48W');
  assert.equal(frameLabel(frames[3]), "0xA5!");
  const rd = synthI2c({ addr: 0x3c, rw: 1, bytes: [0x41], n: 800 });
  const f2 = decodeI2c(rd.scl, rd.sda).frames;
  assert.equal(f2[1].rw, 'R');
  assert.equal(frameLabel(f2[2]), "0x41 'A'");
});

test('SPI: all four modes, gaps between bytes', () => {
  const bytes = [0x9f, 0x00, 0xff, 0x5a, 0x81];
  for (let mode = 0; mode < 4; mode++) {
    const cpol = mode >> 1;
    const cpha = mode & 1;
    const { clk, mosi } = synthSpi(bytes, { cpol, cpha, bitSamples: 16, n: 2048, gap: 3 });
    const r = decodeSpi(noisy(clk, 30), noisy(mosi, 30, 3), { cpol, cpha });
    assert.deepEqual(r.frames.map((f) => f.value), bytes, `mode ${mode}`);
  }
  // the wrong clock polarity samples on the other edge: shifted bits
  const { clk, mosi } = synthSpi([0x9f, 0x5a], { cpol: 0, cpha: 0, n: 1024 });
  assert.notDeepEqual(decodeSpi(clk, mosi, { cpol: 0, cpha: 1 }).frames.map((f) => f.value), [0x9f, 0x5a]);
});

test('decoded frames as CSV', () => {
  const csv = framesCsv([{ kind: 'data', value: 0x41, start: 10, end: 20, error: '' }, { kind: 'addr', value: 0x48, rw: 'W', ack: true, start: 30, end: 40 }], 1000);
  assert.equal(csv, 'index,time_us,kind,value_hex,char,ack,rw,error\n0,10.000,data,0x41,A,,,\n1,30.000,addr,0x48,H,ACK,W,\n');
});

// ---------------------------------------------------------------- power, V-I, refs

test('power: resistive and reactive loads over whole periods', () => {
  const n = 2000;
  const sampleNs = 10000;   // 20 ms capture, 50 Hz -> one period ... use 5 periods
  const f = 250;
  const v = new Float64Array(n);
  const i = new Float64Array(n);
  const j = new Float64Array(n);
  for (let k = 0; k < n; k++) {
    const ph = 2 * Math.PI * f * k * sampleNs * 1e-9;
    v[k] = 1000 * Math.sin(ph);              // 1 V peak at the input
    i[k] = 500 * Math.sin(ph);               // 0.5 V on CH2
    j[k] = 500 * Math.sin(ph - Math.PI / 3); // 60° lag
  }
  const r = powerAnalysis(v, i, sampleNs, { probe: 10, ampsPerVolt: 2 });
  // 10 V peak, 1 A peak: P = 10·1/2 = 5 W, PF 1
  assert.ok(Math.abs(r.pAvg - 5) < 0.02, r.pAvg);
  assert.ok(Math.abs(r.vRms - 10 / Math.SQRT2) < 0.02);
  assert.ok(Math.abs(r.pf - 1) < 0.001);
  assert.ok(Math.abs(r.freqHz - f) < 1);
  assert.ok(Math.abs(r.energyJ - 5 * 0.02) < 0.001);
  const q = powerAnalysis(v, j, sampleNs, { probe: 10, ampsPerVolt: 2 });
  assert.ok(Math.abs(q.pf - 0.5) < 0.01, q.pf);
  assert.ok(Math.abs(q.reactive - 5 * Math.sin(Math.PI / 3)) < 0.05);
  assert.equal(powerAnalysis(new Float64Array(1), new Float64Array(1), 1), null);
});

test('V-I: resistor slope, diode knee, range', () => {
  const n = 400;
  const v = new Float64Array(n);
  const ir = new Float64Array(n);
  const id = new Float64Array(n);
  for (let k = 0; k < n; k++) {
    v[k] = 3000 * Math.sin((2 * Math.PI * k) / n);   // mV at CH1
    ir[k] = (v[k] / 1000 / 1000) * 100 * 1000;        // 1 kΩ, 100 Ω shunt -> CH2 mV
    id[k] = v[k] > 600 ? (v[k] - 600) * 0.5 : 0;
  }
  const r = xyPairs(v, ir, { shuntOhm: 100 });
  const s = viSummary(r.x, r.y);
  assert.ok(Math.abs(s.ohms - 1000) < 1);
  assert.equal(viKind(s), 'resistor');
  const d = xyPairs(v, id, { shuntOhm: 100 });
  const sd = viSummary(d.x, d.y);
  assert.equal(viKind(sd), 'diode');
  assert.ok(sd.kneeFwd > 0.6 && sd.kneeFwd < 0.9, sd.kneeFwd);
  assert.equal(sd.kneeRev, null);
  assert.equal(viKind(viSummary(v.map((x) => x / 1000), new Float64Array(n))), 'open');
  assert.equal(niceRange([0.3, -0.71]), 1);
  assert.equal(niceRange([0.0042]), 0.005);
  assert.equal(niceRange([]), 1);
});

test('reference waveforms: save, JSON round trip, validation', () => {
  const refs = new RefStore();
  assert.equal(refs.any, false);
  refs.save('A', { ch1: [1, 2, 3], ch2: [4, 5, 6], sampleNs: 20, vdivMv: [500, 1000] }, 'golden');
  assert.ok(refs.any);
  const json = JSON.stringify(refs.toJSON());
  const other = new RefStore();
  assert.deepEqual(other.load(json), ['A']);
  assert.deepEqual([...other.slots.A.ch2], [4, 5, 6]);
  assert.equal(other.slots.A.label, 'golden');
  assert.throws(() => other.load('{"format":"x"}'), /not an OpenScope/);
  assert.throws(() => other.load({ format: 'openscope-ref', refs: { B: { ch1: [1, 'x'], ch2: [1, 2], sampleNs: 1 } } }), /bad reference B/);
  other.clear('A');
  assert.equal(other.any, false);
});

// ---------------------------------------------------------------- PWL / CSV -> ARB

test('SPICE numbers', () => {
  assert.ok(Math.abs(parseSpiceNumber('2.5u') - 2.5e-6) < 1e-20);
  assert.equal(parseSpiceNumber('1m'), 1e-3);
  assert.equal(parseSpiceNumber('1M'), 1e-3);   // SPICE: M is milli
  assert.equal(parseSpiceNumber('1meg'), 1e6);
  assert.equal(parseSpiceNumber('10k'), 1e4);
  assert.equal(parseSpiceNumber('3.3V'), 3.3);
  assert.equal(parseSpiceNumber('1e-3s'), 1e-3);
  assert.equal(parseSpiceNumber('-.5'), -0.5);
  assert.equal(parseSpiceNumber('abc'), null);
});

test('PWL import: files, inline sources, continuations, relative times', () => {
  const file = '* LTspice\n0 0\n1m 1\n2m 0 ; comment\n';
  assert.deepEqual(fromPwl(file), [{ t: 0, v: 0 }, { t: 1e-3, v: 1 }, { t: 2e-3, v: 0 }]);
  const inline = 'V1 in 0 PWL(0 0 1u 3.3\n+ 2u 3.3 +1u 0)';
  const p = fromPwl(inline);
  assert.equal(p.length, 4);
  assert.ok(Math.abs(p[3].t - 3e-6) < 1e-15);
  assert.deepEqual(fromPwl('time voltage\n0 1\n1 2'), [{ t: 0, v: 1 }, { t: 1, v: 2 }]);
  assert.throws(() => fromPwl('0 0\n2 1\n1 0'), /backwards/);
  assert.throws(() => fromPwl('0 0'), /two points/);
  // round trip with the exporter
  const back = fromPwl(toPwl(Float64Array.from([0, 1000, -500]), 1000));
  assert.deepEqual(back.map((x) => x.v), [0, 1, -0.5]);
  assert.ok(Math.abs(back[2].t - 2e-6) < 1e-12);
});

test('CSV import: one or two columns, headers, decimal comma', () => {
  assert.deepEqual(fromCsv('value\n1\n2\n3').map((p) => p.v), [1, 2, 3]);
  assert.ok(fromCsv('1\n2')[0].uniform);
  assert.deepEqual(fromCsv('t;v\n0;1,5\n0,001;2,5'), [{ t: 0, v: 1.5 }, { t: 0.001, v: 2.5 }]);
  assert.deepEqual(fromCsv('# c\ntime,volts\n0,0\n1m,1\n'), [{ t: 0, v: 0 }, { t: 1e-3, v: 1 }]);
  assert.throws(() => fromCsv('1\nx'), /bad CSV/);
});

test('resampling and ARB bytes', () => {
  // triangle 0..1..0 over 2 ms -> 8 points, no endpoint duplicate
  const tri = resample([{ t: 0, v: 0 }, { t: 1, v: 1 }, { t: 2, v: 0 }], 8);
  assert.deepEqual([...tri], [0, 0.25, 0.5, 0.75, 1, 0.75, 0.5, 0.25]);
  // uniform samples wrap around
  assert.deepEqual([...resample(fromCsv('0\n1'), 4)], [0, 0.5, 1, 0.5]);
  assert.equal(resample([{ t: 0, v: 1 }, { t: 1, v: 2 }], 99999).length, 2048);
  const { bytes, vpp, min } = toArbBytes(Float64Array.from([-1, 0, 1]));
  assert.deepEqual([...bytes], [0, 128, 255]);
  assert.equal(vpp, 2);
  assert.equal(min, -1);
  assert.deepEqual([...toArbBytes([5, 5]).bytes], [128, 128]);
  assert.equal(periodOf([{ t: 0, v: 0 }, { t: 0.02, v: 1 }]), 0.02);
  assert.equal(periodOf(fromCsv('1\n2')), null);
});

test('ARB upload commands fit the line limit', () => {
  const bytes = Uint8Array.from({ length: 1000 }, (_, k) => k & 255);
  const lines = arbUpload(bytes);
  assert.equal(lines[0], 'ARB:LOAD 1000');
  assert.equal(lines.at(-1), 'ARB:END');
  assert.equal(lines.length, 2 + Math.ceil(1000 / ARB_CHUNK));
  assert.equal(lines[1], `ARB:DATA ${Array.from({ length: 40 }, (_, k) => k.toString(16).toUpperCase().padStart(2, '0')).join('')}`);
  for (const l of lines) {
    checkCommand(l);
    assert.ok(l.length <= MAX_LINE);
  }
  assert.throws(() => cmd.arbData(new Uint8Array(41)), /40/);
  assert.throws(() => arbUpload(new Uint8Array(1)), /2\.\.2048/);
  assert.throws(() => arbUpload(new Uint8Array(2049)), /2\.\.2048/);
  assert.deepEqual(parseArb('N=1024 SRC=USB'), { samples: 1024, source: 'USB' });
  assert.equal(parseArb('ERR unknown command, try HELP'), null);
  assert.equal(capabilities(parseIdn('OpenScope,F2C23T,HW4.0,v2026.10.1-u8')).u9, false);
  assert.equal(capabilities(parseIdn('OpenScope,F2C23T,HW4.0,v2026.10.1-u9')).u9, true);
});

test('the demo meter takes an ARB upload and plays it', async () => {
  const s = new Session({ demoPort: () => createDemoPort(), pollMs: 20, linkOptions: { quietMs: 10 } });
  assert.ok(await s.connect());
  assert.ok(s.caps.u9);
  const progress = [];
  const square = Uint8Array.from({ length: 100 }, (_, k) => (k < 50 ? 255 : 0));
  const saved = await s.uploadArb(square, { save: true, onProgress: (f) => progress.push(f) });
  assert.equal(saved, 'ARB_01.CSV');
  assert.equal(progress.at(-1), 1);
  assert.deepEqual(await s.arb(), { samples: 100, source: 'USB' });
  assert.equal((await s.gen()).wave, 'ARB');
  await s.send(cmd.setScreen('SCOPE'));
  const w = await s.wave();
  const mx = Math.max(...w.ch1);
  const mn = Math.min(...w.ch1);
  assert.ok(mx > 1500 && mn < -1500, `${mn}..${mx}`);   // ±1.65 V square
  await assert.rejects(s.send('ARB:END'), /not available/);
  await s.disconnect();
});

test('demo firmware: ARB protocol errors and demo signals', () => {
  const fw = new DemoFirmware();
  assert.equal(fw.execute('ARB:DATA 00'), 'ERR not available now\n');
  assert.equal(fw.execute('ARB:LOAD 1'), 'ERR out of range\n');
  assert.equal(fw.execute('ARB:LOAD 2'), 'OK\n');
  assert.equal(fw.execute('ARB:DATA 0G'), 'ERR bad number\n');
  assert.equal(fw.execute('ARB:DATA 0011FF'), 'ERR out of range\n');
  assert.equal(fw.execute('ARB:DATA 00'), 'OK\n');
  assert.equal(fw.execute('ARB:END'), 'ERR out of range\n');   // one sample missing
  assert.equal(fw.execute('ARB?'), 'N=0 SRC=NONE\n');
  assert.equal(fw.execute('DEMO:SIGNAL BOGUS'), 'ERR unknown signal\n');
  for (const [sig, check] of [
    ['UART', (w) => decodeUart(w.ch1, w.sampleNs).frames.map((f) => f.value)],
    ['I2C', (w) => decodeI2c(w.ch1, w.ch2).frames.filter((f) => f.kind === 'addr').map((f) => f.value)],
    ['SPI', (w) => decodeSpi(w.ch1, w.ch2).frames.slice(0, 2).map((f) => f.value)],
  ]) {
    fw.execute(`DEMO:SIGNAL ${sig}`);
    fw.screen = 'SCOPE';
    const w = parseWave(fw.waveCsv());
    const got = check(w);
    const want = { UART: bytesOf('OpenScope\r\n'), I2C: [0x48], SPI: [0x9f, 0xef] }[sig];
    assert.deepEqual(got.slice(0, want.length), want, sig);
  }
});

// ---------------------------------------------------------------- statistics

test('histogram, fit and drift', () => {
  const h = histogram([1, 2, 2, 3, 3, 3, 4, 4, 5], { bins: 5 });
  assert.deepEqual([...h.counts], [1, 2, 3, 2, 1]);
  assert.equal(h.mean, 3);
  assert.ok(Math.abs(h.std - Math.sqrt(1.5)) < 1e-12);
  assert.deepEqual([...histogram([7, 7, 7]).counts], [3]);
  assert.equal(histogram([]), null);
  const auto = histogram(Array.from({ length: 1000 }, (_, k) => Math.sin(k)));
  assert.ok(auto.counts.length >= 5 && auto.counts.length <= 60);
  const fit = linearFit([0, 1, 2, 3], [1, 3, 5, 7]);
  assert.deepEqual([fit.slope, fit.intercept, fit.r2], [2, 1, 1]);
  assert.equal(linearFit([1, 1], [1, 2]), null);
  // 1 mV per minute over ten minutes of readings
  const times = Array.from({ length: 601 }, (_, k) => 1e6 + k * 1000);
  const d = drift(times, times.map((t) => 5 + ((t - 1e6) / 60000) * 0.001));
  assert.ok(Math.abs(d.perMin - 0.001) < 1e-12);
  assert.ok(Math.abs(d.perHour - 0.06) < 1e-10);
  assert.equal(medianStep([0, 1000, 2000, 9000]), 1);
});

test('Allan deviation: known cases', () => {
  // alternating ±1: averages over even m are 0, m = 1 gives σ² = ½·E[(Δ)²] = ½·4 = 2
  const alt = Array.from({ length: 64 }, (_, k) => (k % 2 ? 1 : -1));
  const a = allanDeviation(alt, 1);
  assert.ok(Math.abs(a[0].adev - Math.SQRT2) < 1e-12);
  assert.ok(a[1].adev < 1e-12);
  assert.deepEqual(a.map((p) => p.tau), [1, 2, 4, 8, 16]);
  // a constant has zero deviation; τ scales with tau0
  assert.ok(allanDeviation(new Array(20).fill(3), 0.5).every((p) => p.adev === 0 && p.tau % 0.5 === 0));
  // white noise falls about as 1/sqrt(τ)
  let x = 7;
  const white = Array.from({ length: 4096 }, () => {
    x = (x * 1103515245 + 12345) % 2147483648;
    return x / 2147483648 - 0.5;
  });
  const w = allanDeviation(white, 1);
  const ratio = w[4].adev / w[0].adev;   // τ 16 vs 1: expect 1/4
  assert.ok(ratio > 0.2 && ratio < 0.3, ratio);
});

// ---------------------------------------------------------------- battery

test('battery test: load mode, trapezoids, cut-off, gaps', () => {
  const b = new BatteryTest({ mode: 'load', loadOhm: 10, cutoffV: 3.0, confirm: 2 });
  b.begin(0);
  // 4.0 V for one hour in 1 s steps across 10 Ω: 400 mA -> 400 mAh, 1.6 Wh
  for (let s = 0; s <= 3600; s++) b.add({ t: s * 1000, v: 4.0, base: 'V' });
  assert.ok(Math.abs(b.mAh - 400) < 1e-6, b.mAh);
  assert.ok(Math.abs(b.wh - 1.6) < 1e-9, b.wh);
  // a 20 s gap is not integrated
  b.add({ t: 3620 * 1000, v: 4.0, base: 'V' });
  assert.ok(Math.abs(b.mAh - 400) < 1e-6);
  b.add({ t: 3621 * 1000, v: 2.0, base: 'Ω' });   // another quantity: skipped
  assert.equal(b.skipped, 1);
  assert.equal(b.add({ t: 3622 * 1000, v: 2.9, base: 'V' }), '');
  assert.equal(b.add({ t: 3623 * 1000, v: 2.9, base: 'V' }), 'cutoff');
  assert.equal(b.active, false);
  assert.equal(b.done, 'cutoff');
  assert.equal(b.add({ t: 3624 * 1000, v: 2.9, base: 'V' }), '');
  assert.equal(b.elapsedS(9e9), 3623);
  const csv = batteryCsv(b).split('\n');
  assert.equal(csv[0], 'time,elapsed_s,voltage_v,current_a,power_w,charge_mah,energy_wh');
  assert.match(csv[2], /,1\.0,4\.0000,0\.40000,1\.60000,0\.111,0\.00044$/);
  assert.equal(hms(3723.9), '01:02:03');
});

test('battery test: current mode with a ramp, refuses a bad load', () => {
  const b = new BatteryTest({ mode: 'current', nominalV: 3.7 });
  b.begin(0);
  b.add({ t: 0, v: 0, base: 'A' });
  b.add({ t: 3600 * 1000 * 0 + 10 * 1000, v: -1, base: 'A' });   // sign of the leads does not matter
  // trapezoid 0..1 A over 10 s = 5 As = 1.3889 mAh
  assert.ok(Math.abs(b.mAh - 5000 / 3600) < 1e-9);
  assert.ok(Math.abs(b.wh - (5 * 3.7) / 3600) < 1e-12);
  assert.equal(b.add({ t: 11000, v: 4, base: 'V' }), '');
  assert.equal(b.skipped, 1);
  assert.equal(b.configure({ mode: 'load' }), false);   // not while running
  const bad = new BatteryTest({ mode: 'load', loadOhm: 0 });
  assert.throws(() => bad.begin(0), /load resistance/);
});

// ---------------------------------------------------------------- servo

test('servo: exact pulses with whole-percent duty, 40..60 Hz', () => {
  for (const ms of [0.5, 1.0, 1.5, 2.0, 2.5]) {
    const s = servoSettings(ms);
    assert.ok(s.freqHz >= 40 && s.freqHz <= 60);
    assert.ok(Number.isInteger(s.duty));
    assert.ok(s.errorUs < 1, `${ms}: ${s.errorUs}`);
    assert.ok(Math.abs((10 * s.duty) / s.freqHz - s.pulseMs) < 1e-12);
  }
  assert.deepEqual(servoSettings(1.5), { freqHz: 40, duty: 6, pulseMs: 1.5, errorUs: 0 });
  for (let ms = 0.5; ms <= 2.5; ms += 0.01) assert.ok(servoSettings(ms).errorUs <= 25, ms);
  assert.equal(servoSettings(9).pulseMs, 2.5);   // clamped
  assert.equal(sweepPulse(0), 1.0);
  assert.equal(sweepPulse(2), 2.0);
  assert.equal(sweepPulse(3), 1.5);
});
