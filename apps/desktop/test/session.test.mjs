import { test } from 'node:test';
import assert from 'node:assert/strict';
import { Session } from '../renderer/src/session.js';
import { createDemoPort } from '../renderer/src/transport/demo.js';
import { IDN, fakePort, sleep } from './helpers.mjs';

const respond = (l) => {
  if (l === '*IDN?') return `${IDN}\n`;
  if (l === 'SCREEN?') return 'DMM\n';
  if (l === 'SYS?') return 'LOAD=1 PEAK=2 RENDER=1.0 FRAME=0.0 BATT=4000 PCT=90 CHG=1\n';
  if (l === 'MEAS:ALL?') return '1.234;V;DCV;;;;;;0;DMM\n';
  return 'OK\n';
};

function serialWith(ports) {
  return { getPorts: async () => ports, requestPort: async () => ports[0] };
}

test('two connect calls at once open the port once', async () => {
  const port = fakePort(respond);
  const s = new Session({ serial: serialWith([port]), pollMs: 20, linkOptions: { quietMs: 10 } });
  const [a, b] = await Promise.all([s.connect(), s.connect()]);
  assert.equal(a, true);
  assert.equal(b, true);
  assert.equal(port.opened, 1);
  assert.equal(s.state, 'on');
  await s.disconnect();
  assert.equal(s.state, 'off');
});

test('only the OpenScope port is used', async () => {
  const other = fakePort(() => 'hello\n', { info: { usbVendorId: 0x2341, usbProductId: 0x0043 } });   // an Arduino
  const s = new Session({ serial: serialWith([other]), pollMs: 20 });
  assert.equal(await s.connect(), false);
  assert.equal(other.opened, 0);
});

test('readings, screen and system status are emitted', async () => {
  const port = fakePort(respond);
  const s = new Session({ serial: serialWith([port]), pollMs: 20, linkOptions: { quietMs: 10 } });
  const readings = [];
  let screen = null;
  let sys = null;
  s.on('reading', (r) => readings.push(r)).on('screen', (x) => (screen = x)).on('system', (x) => (sys = x));
  await s.connect();
  await sleep(150);
  await s.disconnect();
  assert.ok(readings.length >= 2);
  assert.equal(readings[0].value, '1.234');
  assert.equal(screen, 'DMM');
  assert.equal(sys.batteryPct, 90);
});

test('older firmware is polled with MEAS? and MEAS:STAT?', async () => {
  const port = fakePort((l) => {
    if (l === '*IDN?') return 'OpenScope,F2C23T,HW4.0,v2026.10.1-u2\n';
    if (l === 'SCREEN?') return 'DMM\n';
    if (l === 'MEAS?') return '5.000 V DCV HOLD\n';
    if (l === 'MEAS:STAT?') return 'NONE\n';
    return 'ERR unknown command, try HELP\n';
  });
  const s = new Session({ serial: serialWith([port]), pollMs: 20, linkOptions: { quietMs: 10 } });
  const readings = [];
  s.on('reading', (r) => readings.push(r));
  await s.connect();
  await sleep(120);
  await s.disconnect();
  assert.ok(readings.length);
  assert.equal(readings.at(-1).flags.hold, true);
  assert.ok(!port.written.includes('MEAS:ALL?'));
  assert.ok(!port.written.includes('SYS?'));
});

test('an unplugged meter goes back to off and reports the loss', async () => {
  const port = fakePort(respond);
  const s = new Session({ serial: serialWith([port]), pollMs: 20, linkOptions: { quietMs: 10 } });
  let lost = 0;
  s.on('lost', () => ++lost);
  await s.connect();
  port.unplug();
  await sleep(50);
  assert.equal(s.state, 'off');
  assert.equal(lost, 1);
});

test('send() rejects with the device error text', async () => {
  const port = fakePort((l) => (l === '*IDN?' ? `${IDN}\n` : l.startsWith('MEAS:HOLD') ? 'ERR not available now\n' : 'DMM\n'));
  const s = new Session({ serial: serialWith([port]), pollMs: 1000, linkOptions: { quietMs: 10 } });
  await s.connect();
  await assert.rejects(s.send('MEAS:HOLD ON'), /not available now/);
  await s.disconnect();
});

test('the demo device works end to end', async () => {
  const s = new Session({ demoPort: () => createDemoPort(), pollMs: 20, linkOptions: { quietMs: 10 } });
  const readings = [];
  s.on('reading', (r) => readings.push(r));
  assert.equal(await s.connect(), true);
  assert.equal(s.idn.hw, 'HW4.0');
  await s.send('MEAS:MODE ACV');
  await sleep(450);
  const img = await s.screenshot();
  assert.equal(img.width, 320);
  assert.equal(img.rgba.length, 320 * 240 * 4);
  assert.ok(s.streaming);   // u8 demo: readings are pushed
  await s.disconnect();
  const r = readings.at(-1);
  assert.equal(r.mode, 'ACV');
  assert.equal(r.flags.hazard, 2);   // 230 V AC
});
