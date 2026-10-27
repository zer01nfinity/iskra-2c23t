import { test } from 'node:test';
import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import net from 'node:net';

const require = createRequire(import.meta.url);
const { createScpiServer, ieeeBlock } = require('../main/scpi.js');
const {
  MqttPublisher, connectPacket, parsePackets, publishPacket, remainingLength,
} = require('../main/mqtt.js');

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// A socket client that collects everything it receives.
async function client(port) {
  const sock = net.connect(port, '127.0.0.1');
  await new Promise((r) => sock.once('connect', r));
  const c = { sock, data: Buffer.alloc(0) };
  sock.on('data', (d) => {
    c.data = Buffer.concat([c.data, d]);
  });
  c.send = (text) => sock.write(text);
  c.waitFor = async (pred, ms = 2000) => {
    const end = Date.now() + ms;
    while (!pred(c.data)) {
      if (Date.now() > end) throw new Error(`timeout, got ${JSON.stringify(c.data.toString('latin1'))}`);
      await sleep(5);
    }
    return c.data;
  };
  c.lines = (n) => c.waitFor((d) => d.toString('latin1').split('\n').length > n).then((d) => d.toString('latin1').split('\n').slice(0, n));
  return c;
}

// ---------------------------------------------------------------- SCPI

test('SCPI: queries answered, set commands silent, errors queued, blocks', async () => {
  const seen = [];
  let inFlight = 0;
  let maxInFlight = 0;
  const scpi = createScpiServer({
    runCommand: async (c, { binary }) => {
      inFlight += 1;
      maxInFlight = Math.max(maxInFlight, inFlight);
      seen.push([c, binary]);
      await sleep(5);
      inFlight -= 1;
      if (c === '*IDN?') return 'OpenScope,F2C23T,HW4.0,v2026.10.1-u9';
      if (c === 'MEAS?') return '12.345 V DCV';
      if (c === 'WAVE?') return new Uint8Array([65, 10, 66]);
      if (c === 'MEAS:MODE XYZ') throw new Error('unknown mode');
      if (c === 'BODE?') throw new Error('no Bode sweep yet');
      return 'OK';
    },
  });
  const info = await scpi.start(0);
  assert.equal(info.host, '127.0.0.1');
  try {
    const a = await client(info.port);
    a.send('*IDN?\nMEAS:MODE DCV\nMEAS?;SYST:ERR?\r\n');
    assert.deepEqual(await a.lines(3), ['OpenScope,F2C23T,HW4.0,v2026.10.1-u9', '12.345 V DCV', '0,"No error"']);
    a.data = Buffer.alloc(0);
    a.send('MEAS:MODE XYZ\nSYST:ERR?\nSYST:ERR?\nBODE?\n*OPC?\n');
    assert.deepEqual(await a.lines(4), ['-200,"unknown mode"', '0,"No error"', 'ERR no Bode sweep yet', '1']);
    a.data = Buffer.alloc(0);
    a.send('WAVE?\n');
    const blk = await a.waitFor((d) => d.length >= 7);
    assert.deepEqual([...blk], [...Buffer.from('#13A\nB\n')]);
    a.data = Buffer.alloc(0);
    a.send('*CLS\nBOOTLOADER CONFIRM\nSYST:ERR?\n');
    assert.match((await a.lines(1))[0], /^-221,/);
    assert.ok(!seen.some(([c]) => c.startsWith('BOOTLOADER')));
    // two clients share one device: never two commands at once
    const b = await client(info.port);
    a.data = Buffer.alloc(0);
    a.send('MEAS?\nMEAS?\n');
    b.send('*IDN?\nMEAS?\n');
    await a.lines(2);
    await b.lines(2);
    assert.equal(maxInFlight, 1);
    assert.equal(seen.find(([c]) => c === 'WAVE?')[1], true);
    assert.equal(seen.find(([c]) => c === 'MEAS?')[1], false);
    assert.equal(scpi.clients, 2);
    a.sock.destroy();
    b.sock.destroy();
  } finally {
    await scpi.stop();
  }
  assert.equal(scpi.running, false);
});

test('SCPI: long lines, client limit, IEEE blocks', async () => {
  const scpi = createScpiServer({ runCommand: async () => 'OK', maxClients: 1 });
  const { port } = await scpi.start(0);
  try {
    const a = await client(port);
    a.send(`MEAS:${'X'.repeat(120)}?\n`);
    assert.equal((await a.lines(1))[0], 'ERR bad command');
    const b = await client(port);
    assert.match((await b.lines(1))[0], /too many clients/);
    a.sock.destroy();
  } finally {
    await scpi.stop();
  }
  assert.deepEqual([...ieeeBlock(new Uint8Array(12))].slice(0, 4), [...Buffer.from('#212')]);
});

// ---------------------------------------------------------------- MQTT

test('MQTT packets: remaining length, CONNECT, PUBLISH, parser', () => {
  assert.deepEqual([...remainingLength(0)], [0]);
  assert.deepEqual([...remainingLength(127)], [127]);
  assert.deepEqual([...remainingLength(128)], [0x80, 0x01]);
  assert.deepEqual([...remainingLength(16383)], [0xff, 0x7f]);
  assert.deepEqual([...remainingLength(2097152)], [0x80, 0x80, 0x80, 0x01]);
  const c = connectPacket({ clientId: 'ab', username: 'u', password: 'p', keepalive: 30, will: { topic: 't/online', payload: 'false', retain: true } });
  // fixed header, "MQTT", level 4, flags: user+pass+will retain+will+clean
  assert.equal(c[0], 0x10);
  assert.deepEqual([...c.subarray(2, 10)], [0, 4, 77, 81, 84, 84, 4, 0xc0 | 0x20 | 0x04 | 0x02]);
  assert.deepEqual([...c.subarray(10, 12)], [0, 30]);
  const p = publishPacket('a/b', 'hi', { retain: true });
  assert.deepEqual([...p], [0x31, 7, 0, 3, 97, 47, 98, 104, 105]);
  assert.throws(() => publishPacket('a/#', 'x'), /bad topic/);
  const { packets, rest } = parsePackets(Buffer.concat([p, Buffer.from([0x20, 0x02, 0, 0, 0x30])]));
  assert.deepEqual(packets.map((x) => x.type), [3, 2]);
  assert.deepEqual([...rest], [0x30]);
});

// A tiny broker: accepts CONNECT (or refuses with `code`), records PUBLISHes.
async function fakeBroker({ code = 0 } = {}) {
  const got = { connects: [], publishes: [], sockets: [] };
  const server = net.createServer((sock) => {
    got.sockets.push(sock);
    let buf = Buffer.alloc(0);
    sock.on('data', (d) => {
      const { packets, rest } = parsePackets(Buffer.concat([buf, d]));
      buf = Buffer.from(rest);
      for (const p of packets) {
        if (p.type === 1) {
          const idLen = p.body.readUInt16BE(10);
          got.connects.push({ flags: p.body[7], clientId: p.body.subarray(12, 12 + idLen).toString() });
          sock.write(Buffer.from([0x20, 0x02, 0x00, code]));
        } else if (p.type === 3) {
          const tl = p.body.readUInt16BE(0);
          got.publishes.push({ topic: p.body.subarray(2, 2 + tl).toString(), payload: p.body.subarray(2 + tl).toString(), retain: !!(p.flags & 1) });
        } else if (p.type === 14) {
          got.disconnected = true;
        }
      }
    });
    sock.on('error', () => {});
  });
  await new Promise((r) => server.listen(0, '127.0.0.1', r));
  got.port = server.address().port;
  got.close = () => new Promise((r) => {
    for (const s of got.sockets) s.destroy();
    server.close(r);
  });
  return got;
}

const waitUntil = async (fn, ms = 3000) => {
  const end = Date.now() + ms;
  while (!fn()) {
    if (Date.now() > end) throw new Error('timeout');
    await sleep(5);
  }
};

test('MQTT: connect with a will, publish readings and status, reconnect, stop', async () => {
  const broker = await fakeBroker();
  const m = new MqttPublisher();
  const states = [];
  m.onchange = (s) => states.push(s.state);
  try {
    assert.throws(() => m.start({ host: '127.0.0.1', prefix: 'a/#' }), /prefix/);
    m.statusUpdate({ connected: true });   // before the broker: kept for later
    m.start({ host: '127.0.0.1', port: broker.port, prefix: 'lab/meter/', clientId: 'test1' });
    await waitUntil(() => m.state === 'on');
    assert.equal(broker.connects[0].clientId, 'test1');
    assert.equal(broker.connects[0].flags & 0x24, 0x24);   // will + will retain
    assert.ok(m.reading({ v: 1.5, base: 'V' }));
    await waitUntil(() => broker.publishes.length >= 3);
    assert.deepEqual(broker.publishes[0], { topic: 'lab/meter/online', payload: 'true', retain: true });
    assert.deepEqual(broker.publishes[1], { topic: 'lab/meter/status', payload: '{"connected":true}', retain: true });
    assert.deepEqual(broker.publishes[2], { topic: 'lab/meter/reading', payload: '{"v":1.5,"base":"V"}', retain: false });
    // the broker drops the connection: the publisher comes back by itself
    broker.sockets[0].destroy();
    await waitUntil(() => m.state === 'waiting');
    assert.equal(m.reading({ v: 2 }), false);
    await waitUntil(() => m.state === 'on' && broker.connects.length === 2, 4000);
    m.stop();
    await waitUntil(() => broker.disconnected);
    assert.equal(broker.publishes.at(-1).payload, 'false');
    assert.equal(m.state, 'off');
    assert.deepEqual(states.slice(0, 3), ['connecting', 'on', 'waiting']);
  } finally {
    m.stop();
    await broker.close();
  }
});

test('MQTT: a refused login is reported and retried', async () => {
  const broker = await fakeBroker({ code: 4 });
  const m = new MqttPublisher();
  try {
    m.start({ host: '127.0.0.1', port: broker.port, username: 'x', password: 'y' });
    await waitUntil(() => m.state === 'waiting');
    assert.equal(m.status().error, 'bad user name or password');
    assert.equal(broker.connects[0].flags & 0xc0, 0xc0);
  } finally {
    m.stop();
    await broker.close();
  }
});
