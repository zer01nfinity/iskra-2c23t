import { test } from 'node:test';
import assert from 'node:assert/strict';
import { isNumeric, siFormat, toBase, unitInfo } from '../renderer/src/units.js';
import { describeReading, diodeClass, sampleOf } from '../renderer/src/meter.js';
import { TrendBuffer } from '../renderer/src/trend.js';
import { niceStep, niceTimeStep, valueRange } from '../renderer/src/chart/scale.js';
import { Recorder, toCsv } from '../renderer/src/logger.js';
import { STRINGS, createI18n } from '../renderer/src/i18n.js';
import { parseMeasAll } from '../renderer/src/protocol/replies.js';

const reading = (line) => parseMeasAll(line);

test('units and SI formatting', () => {
  assert.equal(unitInfo('KOHM').text, 'kΩ');
  assert.equal(unitInfo('MF').factor, 1e-3);      // millifarad
  assert.equal(unitInfo('MOHM').factor, 1e6);     // megaohm
  assert.equal(toBase('4.7', 'KOHM'), 4700);
  assert.equal(toBase('OPEN', 'V'), null);
  for (const ok of ['0', '-0.5', '12.345', '0.000']) assert.ok(isNumeric(ok), ok);
  for (const bad of ['', '1.', '.5', 'OL', 'OPEN', 'L1UE', 'AUTO', '1e3']) assert.ok(!isNumeric(bad), bad);
  assert.equal(siFormat(0.004712, 'V'), '4.712 mV');
  assert.equal(siFormat(-0.004712, 'V'), '-4.712 mV');
  assert.equal(siFormat(0, 'V'), '0 V');
  assert.equal(siFormat(4700, 'Ω'), '4.7 kΩ');
  assert.equal(siFormat(2.2e9, 'Ω'), '2.2 GΩ');
  assert.equal(siFormat(1e-13, 'F'), '0.1 pF');
  assert.equal(siFormat(999.96, 'V'), '1 kV');   // rounding moves to the next prefix
  assert.equal(siFormat(NaN, 'V'), '—');
});

test('readings: overload, hazard, diode, live wire, other screen', () => {
  assert.equal(describeReading(reading('OPEN;;RES;;;;;;0;DMM')).aux.key, 'overload');
  assert.equal(describeReading(reading('OPEN;;DIODE;;;;;;0;DMM')).aux.key, 'd_open');
  assert.equal(describeReading(reading('OL;;DCV;L;;;;;0;DMM')).aux.key, 'beyondRange');
  const hv = describeReading(reading('230.0;V;ACV;D;;;;;0;DMM'));
  assert.equal(hv.alert.key, 'hvDanger');
  assert.ok(hv.aux.key === 'db' && Math.abs(hv.aux.args.dbv - 47.23) < 0.01);
  // firmware without the W/D flags: computed locally
  assert.equal(describeReading(reading('45.00;V;AUTO;;;;;;0;DMM')).alert.key, 'hvDanger');
  assert.equal(describeReading(reading('45.00;V;DCV;;;;;;0;DMM')).alert.key, 'hvWarn');
  assert.equal(describeReading(reading('0.612;V;DIODE;;;;;;0;DMM')).aux.key, 'd_si');
  assert.equal(describeReading(reading('L1UE;;LIVE;;;;;;0;DMM')).aux.key, 'live_no');
  assert.equal(describeReading(reading(';;DCV;;;;;;0;OTHER')).alert.key, 'notDmm');
  assert.equal(diodeClass(0.3), 'd_schottky');
  assert.equal(diodeClass(2.0), 'd_led');
});

test('held readings are not new trend samples', () => {
  assert.equal(sampleOf(reading('1.000;V;DCV;H;;;;;0;DMM'), 1), null);
  assert.equal(sampleOf(reading('OPEN;;RES;;;;;;0;DMM'), 1), null);
  assert.deepEqual(sampleOf(reading('2.500;MV;DCV;R;;;;;0;DMM'), 5), {
    t: 5, v: 0.0025, base: 'V', raw: '2.500', unit: 'mV', mode: 'DCV', rel: true,
  });
});

test('trend buffer: ring, windows, unit changes, per-column min/max', () => {
  const tb = new TrendBuffer(5);
  for (let i = 0; i < 8; i++) tb.push(i * 1000, i, 'V');
  assert.equal(tb.length, 5);
  assert.equal(tb.first().v, 3);
  assert.equal(tb.lowerBound(5500), 3);
  assert.equal(tb.nearest(5600).v, 6);
  tb.push(9000, 1, 'Ω');
  assert.equal(tb.length, 1);

  const big = new TrendBuffer(100000);
  for (let i = 0; i < 100000; i++) big.push(i, Math.sin(i / 100), 'V');
  const { cols, min, max } = big.columns(0, 99999, 500);
  assert.ok(cols.length <= 500);
  assert.ok(min < -0.99 && max > 0.99);
});

test('axis scaling', () => {
  assert.equal(niceStep(0.13), 0.1);
  assert.equal(niceStep(0.3), 0.2);
  assert.equal(niceTimeStep(20000), 30000);
  const flat = valueRange(0, 0);
  assert.ok(flat.lo < 0 && flat.hi > 0);
  const rail = valueRange(12, 12);
  assert.ok(rail.lo < 12 && rail.hi > 12 && rail.hi - rail.lo < 0.1);
  // a 5 mV drift on 12 V stays visible (not widened to ±1 %)
  const drift = valueRange(12.000, 12.005);
  assert.ok(drift.hi - drift.lo < 0.01);
});

test('CSV: BOM, quoting, relative flag', () => {
  const rec = new Recorder();
  rec.toggle(0);
  rec.add({ t: 1000, v: 4700, base: 'Ω', raw: '4.700', unit: 'kΩ', mode: 'RES', rel: false });
  rec.add({ t: 2000, v: 1, base: 'V', raw: '1,000', unit: 'V', mode: 'DCV', rel: true });
  const csv = toCsv(rec.rows, rec.start);
  assert.ok(csv.startsWith('﻿time,'));
  assert.ok(csv.includes(',4.700,kΩ,4700.000,Ω,RES,0'));
  assert.ok(csv.includes(',"1,000",V,'));
  assert.equal(rec.durationS(), 2);
  // markers go into the note column of the next sample
  assert.ok(rec.mark('power on'));
  assert.ok(rec.mark('load 2 A'));
  rec.add({ t: 3000, v: 2, base: 'V', raw: '2.000', unit: 'V', mode: 'DCV', rel: false });
  rec.add({ t: 4000, v: 2, base: 'V', raw: '2.000', unit: 'V', mode: 'DCV', rel: false });
  const marked = toCsv(rec.rows, rec.start).split('\n');
  assert.ok(marked[0].endsWith(',note'));
  assert.ok(marked[3].endsWith(',DCV,0,power on; load 2 A'));
  assert.ok(marked[4].endsWith(',DCV,0,'));
  assert.equal(rec.marks, 2);
  rec.toggle(5000);
  assert.equal(rec.mark('ignored'), false);   // not recording
});

test('both languages have the same strings', () => {
  assert.deepEqual(Object.keys(STRINGS.uk).sort(), Object.keys(STRINGS.en).sort());
  const store = new Map();
  const i18n = createI18n({ storage: { getItem: (k) => store.get(k), setItem: (k, v) => store.set(k, v) } });
  assert.equal(i18n.lang, 'uk');
  i18n.setLang('en');
  assert.equal(createI18n({ storage: { getItem: (k) => store.get(k), setItem() {} } }).lang, 'en');
  i18n.setLang('xx');
  assert.equal(i18n.lang, 'en');
  assert.equal(createI18n({ preferred: 'zz' }).lang, 'uk');
  assert.equal(i18n.t('missing_key'), 'missing_key');
});
