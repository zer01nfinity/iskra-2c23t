// Local HTTP API for dashboards and home automation (Grafana, Home Assistant,
// Node-RED, scripts). Listens on 127.0.0.1 only and is off until the user
// enables it. Reading endpoints are open to local programs; sending commands
// needs "allow control" and the per-session token.
//
//   GET  /api/reading   latest multimeter reading (JSON)
//   GET  /api/state     reading, device, system status, screen (JSON)
//   GET  /api/events    Server-Sent Events: one "reading" event per reading
//   GET  /metrics       Prometheus text format
//   POST /api/command   {"command": "MEAS:MODE DCV"} with "Authorization: Bearer <token>"
const http = require('http');
const crypto = require('crypto');

const LOCAL_HOSTS = /^(localhost|127\.0\.0\.1|\[::1\])(:\d+)?$/i;

function promLabel(v) {
  return String(v ?? '').replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\n/g, ' ');
}

function metrics(state) {
  const r = state.reading;
  const lines = [
    '# HELP openscope_connected 1 when the meter is connected.',
    '# TYPE openscope_connected gauge',
    `openscope_connected ${state.connected ? 1 : 0}`,
  ];
  if (r && Number.isFinite(r.v)) {
    lines.push(
      '# HELP openscope_reading Multimeter reading in base units (V, A, Ohm, F, degC).',
      '# TYPE openscope_reading gauge',
      `openscope_reading{unit="${promLabel(r.base)}",mode="${promLabel(r.mode)}"} ${r.v}`,
    );
  }
  if (state.system) {
    lines.push(
      '# TYPE openscope_battery_percent gauge',
      `openscope_battery_percent ${state.system.batteryPct}`,
      '# TYPE openscope_battery_volts gauge',
      `openscope_battery_volts ${state.system.batteryMv / 1000}`,
      '# TYPE openscope_cpu_load_percent gauge',
      `openscope_cpu_load_percent ${state.system.loadPct}`,
    );
  }
  return `${lines.join('\n')}\n`;
}

function readBody(req, limit = 4096) {
  return new Promise((resolve, reject) => {
    let body = '';
    req.on('data', (c) => {
      body += c;
      if (body.length > limit) {
        reject(new Error('body too large'));
        req.destroy();
      }
    });
    req.on('end', () => resolve(body));
    req.on('error', reject);
  });
}

// getState() -> {connected, reading, idn, system, screen}; runCommand(text) -> Promise<reply>
function createApiServer({ getState, runCommand }) {
  let server = null;
  let options = { allowControl: false, token: '' };
  const clients = new Set();

  const send = (res, code, body, type = 'application/json; charset=utf-8') => {
    res.writeHead(code, { 'Content-Type': type, 'Cache-Control': 'no-store', 'X-Content-Type-Options': 'nosniff' });
    res.end(typeof body === 'string' ? body : JSON.stringify(body));
  };

  async function handle(req, res) {
    // DNS-rebinding guard: a web page that points its own name at 127.0.0.1
    // still sends its name in Host.
    if (!LOCAL_HOSTS.test(req.headers.host || '')) return send(res, 403, { error: 'forbidden host' });
    const url = new URL(req.url, 'http://localhost');
    if (req.method === 'GET' && url.pathname === '/api/reading') {
      const s = getState();
      return send(res, 200, { connected: s.connected, reading: s.reading });
    }
    if (req.method === 'GET' && url.pathname === '/api/state') return send(res, 200, getState());
    if (req.method === 'GET' && url.pathname === '/metrics') return send(res, 200, metrics(getState()), 'text/plain; version=0.0.4');
    if (req.method === 'GET' && url.pathname === '/api/events') {
      res.writeHead(200, { 'Content-Type': 'text/event-stream', 'Cache-Control': 'no-store', Connection: 'keep-alive' });
      res.write(': openscope\n\n');
      clients.add(res);
      req.on('close', () => clients.delete(res));
      return undefined;
    }
    if (req.method === 'POST' && url.pathname === '/api/command') {
      if (!options.allowControl) return send(res, 403, { error: 'control is disabled in the app' });
      const auth = req.headers.authorization || '';
      const given = Buffer.from(auth.replace(/^Bearer\s+/i, ''));
      const want = Buffer.from(options.token);
      if (given.length !== want.length || !crypto.timingSafeEqual(given, want)) return send(res, 401, { error: 'bad token' });
      if (!/^application\/json/i.test(req.headers['content-type'] || '')) return send(res, 415, { error: 'JSON expected' });
      let command;
      try {
        ({ command } = JSON.parse(await readBody(req)));
      } catch {
        return send(res, 400, { error: 'bad JSON' });
      }
      if (typeof command !== 'string' || !command.trim() || /[\r\n]/.test(command) || command.length > 95) {
        return send(res, 400, { error: 'command must be one protocol line' });
      }
      if (/^\s*BOOTLOADER/i.test(command)) return send(res, 403, { error: 'not over the API' });
      try {
        return send(res, 200, { reply: await runCommand(command) });
      } catch (e) {
        return send(res, 502, { error: e.message });
      }
    }
    if (req.method === 'GET' && url.pathname === '/') {
      return send(res, 200, 'OpenScope Desktop API: /api/reading /api/state /api/events /metrics POST /api/command\n', 'text/plain; charset=utf-8');
    }
    return send(res, 404, { error: 'not found' });
  }

  return {
    get running() {
      return !!server;
    },
    async start(port, { allowControl = false } = {}) {
      await this.stop();
      options = { allowControl, token: crypto.randomBytes(16).toString('hex') };
      server = http.createServer((req, res) => {
        handle(req, res).catch(() => send(res, 500, { error: 'internal error' }));
      });
      await new Promise((resolve, reject) => {
        server.once('error', reject);
        server.listen(port, '127.0.0.1', resolve);
      }).catch((e) => {
        server = null;
        throw e;
      });
      return { url: `http://127.0.0.1:${server.address().port}`, token: options.token, allowControl };
    },
    async stop() {
      for (const c of clients) c.end();
      clients.clear();
      if (!server) return;
      const s = server;
      server = null;
      await new Promise((r) => s.close(r));
    },
    broadcast(reading) {
      const data = `event: reading\ndata: ${JSON.stringify(reading)}\n\n`;
      for (const c of clients) c.write(data);
    },
  };
}

module.exports = { createApiServer, metrics };
