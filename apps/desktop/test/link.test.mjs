import { test } from 'node:test';
import assert from 'node:assert/strict';
import { Link, LinkClosedError, TimeoutError } from '../renderer/src/transport/link.js';
import { IDN, fakePort, sleep } from './helpers.mjs';

const fast = { lineTimeoutMs: 60, blockIdleMs: 80, quietMs: 30 };

async function openLink(respond) {
  const port = fakePort(respond);
  const link = new Link(port, fast);
  await link.open();
  return { port, link };
}

test('replies are matched in order', async () => {
  const { link } = await openLink((l) => (l === '*IDN?' ? `${IDN}\n` : `${l.toLowerCase()}\n`));
  const [a, b] = await Promise.all([link.cmd('SCREEN?'), link.cmd('MEAS?')]);
  assert.equal(a, 'screen?');
  assert.equal(b, 'meas?');
  await link.close();
});

test('a late reply after a timeout does not shift later replies', async () => {
  let slow = true;
  const { link } = await openLink((l) => {
    if (l === '*IDN?') return `${IDN}\n`;
    if (l === 'SCREEN?' && slow) {
      slow = false;
      return { delayMs: 100, reply: 'DMM\n' };   // arrives after the 60 ms timeout
    }
    return `${l}-reply\n`;
  });
  await link.cmd('*IDN?');
  await assert.rejects(link.cmd('SCREEN?'), TimeoutError);
  await sleep(50);                                 // the stale "DMM" lands now
  assert.equal(await link.cmd('MEAS:ALL?'), 'MEAS:ALL?-reply');
  assert.equal(await link.cmd('GEN?'), 'GEN?-reply');
  await link.close();
});

test('resync skips leftovers without asking twice', async () => {
  const { port, link } = await openLink((l) => (l === '*IDN?' ? `${IDN}\n` : 'X\n'));
  port.push('stale-1\nstale-2\n');                 // an earlier session's leftovers
  assert.equal(await link.cmd('A'), 'X');
  assert.equal(port.written.filter((l) => l === '*IDN?').length, 1);
  await link.close();
});

test('binary blocks: chunked delivery and ERR instead of a block', async () => {
  const payload = new Uint8Array(5000).map((_, i) => i & 0xff);
  const { port, link } = await openLink((l) => {
    if (l === '*IDN?') return `${IDN}\n`;
    if (l === 'WAVE?') return 'ERR no captured frame\n';
    if (l === 'SCREENSHOT?') {
      const head = new TextEncoder().encode(`#4${payload.length}`);
      for (let i = 0; i < payload.length; i += 512) {
        setTimeout(() => port.push(payload.subarray(i, i + 512)), 5 + i / 512);
      }
      return head;
    }
    return null;
  });
  const shot = link.cmd('SCREENSHOT?', { binary: true });
  setTimeout(() => port.push('\n'), 60);
  assert.deepEqual(await shot, payload);
  await assert.rejects(link.cmd('WAVE?', { binary: true }), /ERR no captured frame/);
  await link.close();
});

test('a slow but progressing block is not timed out', async () => {
  const { port, link } = await openLink((l) => (l === '*IDN?' ? `${IDN}\n` : null));
  await link.cmd('*IDN?');
  const p = link.cmd('SCREENSHOT?', { binary: true });
  port.push('#3100');
  for (let i = 0; i < 10; i++) {
    await sleep(40);                               // 400 ms total > blockIdleMs, but always moving
    port.push(new Uint8Array(10));
  }
  port.push('\n');
  assert.equal((await p).length, 100);
  await link.close();
});

test('write failure rejects and the link recovers', async () => {
  const { port, link } = await openLink((l) => (l === '*IDN?' ? `${IDN}\n` : 'OK\n'));
  await link.cmd('*IDN?');
  port.failWrites = true;
  await assert.rejects(link.cmd('A'));
  port.failWrites = false;
  assert.equal(await link.cmd('B'), 'OK');
  await link.close();
});

test('unplugging ends pending commands and reports the loss once', async () => {
  const { port, link } = await openLink((l) => (l === '*IDN?' ? `${IDN}\n` : null));
  await link.cmd('*IDN?');
  let lost = 0;
  link.onclose = () => ++lost;
  const p = link.cmd('MEAS:ALL?');
  port.unplug();
  await assert.rejects(p, LinkClosedError);
  await assert.rejects(link.cmd('X'), LinkClosedError);
  assert.equal(lost, 1);
});
