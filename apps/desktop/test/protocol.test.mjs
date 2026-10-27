import { test } from 'node:test';
import assert from 'node:assert/strict';
import { FrameDecoder, ProtocolError } from '../renderer/src/protocol/framing.js';
import { checkCommand, cmd } from '../renderer/src/protocol/commands.js';
import {
  capabilities, parseGen, parseIdn, parseMeas, parseMeasAll, parseStats, parseSys,
} from '../renderer/src/protocol/replies.js';
import { fixture } from './helpers.mjs';

const enc = new TextEncoder();

function block(payload) {
  const len = String(payload.length);
  return new Uint8Array([...enc.encode(`#${len.length}${len}`), ...payload, 0x0a]);
}

test('lines: CRLF, split chunks, several per chunk', () => {
  const d = new FrameDecoder();
  d.push(enc.encode('OK\r'));
  assert.equal(d.takeLine(), undefined);
  d.push(enc.encode('\nDMM\nSC'));
  assert.equal(d.takeLine(), 'OK');
  assert.equal(d.takeLine(), 'DMM');
  assert.equal(d.takeLine(), undefined);
  d.push(enc.encode('OPE\n'));
  assert.equal(d.takeLine(), 'SCOPE');
});

test('blocks decode at every split point', () => {
  const payload = new Uint8Array(300).map((_, i) => (i * 7) & 0xff);
  payload[10] = 0x0a;   // newlines inside the data must not split it
  const bytes = block(payload);
  for (let cut = 0; cut <= bytes.length; cut++) {
    const d = new FrameDecoder();
    d.push(bytes.subarray(0, cut));
    const first = d.takeBlock();
    if (cut < bytes.length) assert.equal(first, undefined, `cut ${cut}`);
    d.push(bytes.subarray(cut));
    const got = first || d.takeBlock();
    assert.deepEqual(got, payload, `cut ${cut}`);
    assert.equal(d.length, 0);
  }
});

test('an ERR line in place of a block, and malformed headers', () => {
  const d = new FrameDecoder();
  d.push(enc.encode('ERR no captured frame\n'));
  const e = d.takeBlock();
  assert.ok(e instanceof ProtocolError && e.message.startsWith('ERR'));
  d.push(enc.encode('#0junk'));
  assert.ok(d.takeBlock() instanceof ProtocolError);
  d.push(enc.encode('#2x1'));
  assert.ok(d.takeBlock() instanceof ProtocolError);
  assert.equal(d.length, 0);
});

test('large blocks grow the buffer without losing data', () => {
  const payload = new Uint8Array(153666).map((_, i) => i & 0xff);
  const bytes = block(payload);
  const d = new FrameDecoder();
  for (let i = 0; i < bytes.length; i += 64) d.push(bytes.subarray(i, i + 64));
  assert.deepEqual(d.takeBlock(), payload);
});

test('commands are single lines of at most 95 bytes', () => {
  assert.equal(checkCommand(cmd.setMode('DCV')), 'MEAS:MODE DCV');
  assert.equal(cmd.flag('HOLD', true), 'MEAS:HOLD ON');
  assert.throws(() => checkCommand('A\nB'));
  assert.throws(() => checkCommand(''));
  assert.throws(() => checkCommand('X'.repeat(96)));
});

test('parsers match the firmware golden replies', () => {
  const f = fixture();
  const idn = parseIdn(f['*IDN?']);
  assert.equal(idn.hw, 'HW4.0');
  assert.deepEqual(idn.build, [2026, 10, 1, 1]);

  const all = parseMeasAll(f['MEAS:ALL?']);
  assert.deepEqual(all, {
    value: '12.345', unit: 'V', mode: 'ACV',
    flags: { hold: false, rel: true, lock: true, hazard: 2 },
    stats: { min: '1.000', avg: '1.500', max: '2.000', unit: 'V', count: 42 },
    dmm: true,
  });
  assert.deepEqual(parseMeas(f['MEAS?']), {
    value: '12.345', unit: 'V', mode: 'ACV', flags: { hold: false, rel: true, lock: true, hazard: 0 },
  });
  assert.deepEqual(parseStats(f['MEAS:STAT?']), { min: '1.000', avg: '1.500', max: '2.000', unit: 'V', count: 42 });
  assert.deepEqual(parseGen(f['GEN?']), {
    wave: 'SINE', freqHz: 1000, dutyPercent: 50, ampVolts: 3.3, output: false, sweep: 0, fm: 0,
  });
  assert.equal(parseSys(f['SYS?']).frameMs, 45);
  assert.equal(parseMeasAll(f['MEAS:MODE CONT']), null);   // an ERR line
});

test('MEAS:ALL? edge cases', () => {
  assert.equal(parseMeasAll(';;DCV;;;;;;0;OTHER').dmm, false);
  assert.equal(parseMeasAll(';;DCV;;;;;;0;OTHER').stats, null);
  assert.equal(parseMeasAll('OPEN;;RES;H;;;;;0;DMM').flags.hold, true);
  assert.equal(parseMeasAll('1;V;DCV'), null);
  assert.deepEqual(parseMeas('OPEN DCV HOLD'), {
    value: 'OPEN', unit: '', mode: 'DCV', flags: { hold: true, rel: false, lock: false, hazard: 0 },
  });
  assert.equal(parseMeas('NONE').value, '');
});

test('capabilities come from the firmware version', () => {
  const old = capabilities(parseIdn('OpenScope,F2C23T,HW4.0,v2026.10.1-u2'));
  assert.equal(old.measAll, false);
  const cur = capabilities(parseIdn('OpenScope,F2C23T,HW4.0,v2026.10.1-u7'));
  assert.deepEqual(cur, { measAll: true, bootloader: true, rawAndSys: true, u8: false, u9: false });
  assert.equal(capabilities(parseIdn('OpenScope,F2C23T,<HW4.0,v2026.10.1-u7')).bootloader, false);
  assert.equal(capabilities(parseIdn('OpenScope,F2C23T,HW4.0,v2027.1.0')).measAll, true);
});
