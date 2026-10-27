// Minimal MQTT 3.1.1 publisher (no dependencies): CONNECT with a last will,
// PUBLISH at QoS 0, PINGREQ keep-alive, DISCONNECT, and reconnect with
// back-off. Topics:
//   <prefix>/online   "true" / "false" (retained; "false" is the last will)
//   <prefix>/reading  every multimeter reading as JSON
//   <prefix>/status   connection, device and battery as JSON (retained)
const net = require('net');
const tls = require('tls');

// ---- packet encoding ----

function remainingLength(n) {
  const out = [];
  do {
    let b = n % 128;
    n = Math.floor(n / 128);
    if (n > 0) b |= 0x80;
    out.push(b);
  } while (n > 0);
  return Buffer.from(out);
}

function str(s) {
  const b = Buffer.from(String(s), 'utf8');
  if (b.length > 0xffff) throw new RangeError('string too long');
  const len = Buffer.alloc(2);
  len.writeUInt16BE(b.length);
  return Buffer.concat([len, b]);
}

function packet(type, flags, body) {
  return Buffer.concat([Buffer.from([(type << 4) | flags]), remainingLength(body.length), body]);
}

function connectPacket({ clientId, username = '', password = '', keepalive = 30, will = null, clean = true }) {
  let flags = clean ? 0x02 : 0;
  const payload = [str(clientId)];
  if (will) {
    flags |= 0x04 | (will.retain ? 0x20 : 0);
    payload.push(str(will.topic), str(will.payload));
  }
  if (username) {
    flags |= 0x80;
    payload.push(str(username));
    if (password) {
      flags |= 0x40;
      payload.push(str(password));
    }
  }
  const ka = Buffer.alloc(2);
  ka.writeUInt16BE(keepalive);
  const header = Buffer.concat([str('MQTT'), Buffer.from([4, flags]), ka]);
  return packet(1, 0, Buffer.concat([header, ...payload]));
}

function publishPacket(topic, payload, { retain = false } = {}) {
  if (!topic || /[#+]/.test(topic)) throw new TypeError('bad topic');
  return packet(3, retain ? 1 : 0, Buffer.concat([str(topic), Buffer.from(String(payload), 'utf8')]));
}

const pingPacket = () => Buffer.from([0xc0, 0x00]);
const disconnectPacket = () => Buffer.from([0xe0, 0x00]);

// Splits a byte stream into packets: [{type, flags, body}]; returns the rest.
function parsePackets(buf) {
  const out = [];
  let pos = 0;
  for (;;) {
    if (buf.length - pos < 2) break;
    let mult = 1;
    let len = 0;
    let k = pos + 1;
    let ok = false;
    for (let i = 0; i < 4 && k < buf.length; i++, k++) {
      len += (buf[k] & 0x7f) * mult;
      mult *= 128;
      if (!(buf[k] & 0x80)) {
        ok = true;
        k += 1;
        break;
      }
    }
    if (!ok || buf.length < k + len) break;
    out.push({ type: buf[pos] >> 4, flags: buf[pos] & 15, body: buf.subarray(k, k + len) });
    pos = k + len;
  }
  return { packets: out, rest: buf.subarray(pos) };
}

const CONNACK_ERRORS = ['', 'unacceptable protocol version', 'client id rejected', 'server unavailable',
  'bad user name or password', 'not authorised'];

// ---- client ----

class MqttPublisher {
  constructor({ connect = null, now = () => Date.now() } = {}) {
    this.connectFn = connect;   // tests: (opts) -> socket
    this.now = now;
    this.config = null;
    this.socket = null;
    this.state = 'off';   // off | connecting | on | waiting
    this.error = '';
    this.retryMs = 1000;
    this.timer = null;
    this.ping = null;
    this.rx = Buffer.alloc(0);
    this.sent = 0;
    this.onchange = null;
  }

  status() {
    return { state: this.state, error: this.error, sent: this.sent, broker: this.config ? `${this.config.host}:${this.config.port}` : '' };
  }

  setState(state, error = this.error) {
    this.state = state;
    this.error = error;
    this.onchange?.(this.status());
  }

  topic(name) {
    return `${this.config.prefix}/${name}`;
  }

  start(config) {
    this.stop();
    const prefix = String(config.prefix || 'openscope').replace(/\/+$/, '');
    if (!config.host || /[#+]/.test(prefix) || !prefix) throw new TypeError('host and a topic prefix without # or + are required');
    this.config = {
      host: String(config.host),
      port: Number(config.port) || (config.tls ? 8883 : 1883),
      tls: !!config.tls,
      prefix,
      username: config.username || '',
      password: config.password || '',
      clientId: config.clientId || `openscope-${Math.random().toString(16).slice(2, 10)}`,
      keepalive: Math.max(5, Math.min(600, Number(config.keepalive) || 30)),
      retain: !!config.retain,
    };
    this.retryMs = 1000;
    this.open();
    return this.status();
  }

  open() {
    const c = this.config;
    this.setState('connecting', '');
    const opts = { host: c.host, port: c.port, servername: c.host };
    const socket = this.connectFn ? this.connectFn(opts) : c.tls ? tls.connect(opts) : net.connect(opts);
    this.socket = socket;
    this.rx = Buffer.alloc(0);
    const ready = c.tls && !this.connectFn ? 'secureConnect' : 'connect';
    socket.once(ready, () => {
      socket.write(connectPacket({
        clientId: c.clientId,
        username: c.username,
        password: c.password,
        keepalive: c.keepalive,
        will: { topic: this.topic('online'), payload: 'false', retain: true },
      }));
    });
    socket.on('data', (chunk) => this.receive(socket, chunk));
    socket.on('error', (e) => {
      if (this.socket === socket) this.error = e.message;
    });
    socket.on('close', () => this.closed(socket));
    socket.setTimeout?.(c.keepalive * 1500, () => socket.destroy(new Error('broker timeout')));
  }

  receive(socket, chunk) {
    if (this.socket !== socket) return;
    const { packets, rest } = parsePackets(Buffer.concat([this.rx, chunk]));
    this.rx = Buffer.from(rest);
    for (const p of packets) {
      if (p.type === 2) {   // CONNACK
        const code = p.body[1];
        if (code !== 0) {
          this.error = CONNACK_ERRORS[code] || `refused (${code})`;
          socket.destroy();
          return;
        }
        this.retryMs = 1000;
        this.setState('on', '');
        socket.write(publishPacket(this.topic('online'), 'true', { retain: true }));
        if (this.lastStatus) socket.write(publishPacket(this.topic('status'), this.lastStatus, { retain: true }));
        clearInterval(this.ping);
        this.ping = setInterval(() => socket.write(pingPacket()), this.config.keepalive * 1000);
      }
    }
  }

  closed(socket) {
    if (this.socket !== socket) return;
    this.socket = null;
    clearInterval(this.ping);
    this.ping = null;
    if (!this.config) {
      this.setState('off', '');
      return;
    }
    this.setState('waiting', this.error || 'connection closed');
    clearTimeout(this.timer);
    this.timer = setTimeout(() => {
      this.timer = null;
      if (this.config) this.open();
    }, this.retryMs);
    this.retryMs = Math.min(60000, this.retryMs * 2);
  }

  publish(name, payload, { retain = this.config?.retain } = {}) {
    if (this.state !== 'on' || !this.socket) return false;
    this.socket.write(publishPacket(this.topic(name), typeof payload === 'string' ? payload : JSON.stringify(payload), { retain }));
    this.sent += 1;
    return true;
  }

  reading(r) {
    return this.publish('reading', r);
  }

  statusUpdate(s) {
    this.lastStatus = JSON.stringify(s);
    return this.publish('status', this.lastStatus, { retain: true });
  }

  stop() {
    clearTimeout(this.timer);
    clearInterval(this.ping);
    this.timer = null;
    this.ping = null;
    const socket = this.socket;
    if (socket && this.state === 'on') {
      // a clean DISCONNECT suppresses the will, so say "offline" first
      try {
        socket.write(publishPacket(this.topic('online'), 'false', { retain: true }));
      } catch {
        /* closed */
      }
    }
    this.config = null;
    this.socket = null;
    if (socket) {
      socket.end(disconnectPacket());   // flushes the last packets, then closes
      setTimeout(() => socket.destroy(), 1000).unref?.();
    }
    if (this.state !== 'off') this.setState('off', '');
  }
}

module.exports = { MqttPublisher, connectPacket, publishPacket, parsePackets, remainingLength, pingPacket, disconnectPacket };
