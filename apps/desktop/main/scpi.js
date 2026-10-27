// SCPI-style raw socket server (port 5025, like bench instruments), so
// PyVISA, LabVIEW, MATLAB or a plain `nc` can drive the meter:
//
//   import pyvisa
//   m = pyvisa.ResourceManager('@py').open_resource('TCPIP::127.0.0.1::5025::SOCKET',
//                                                   read_termination='\n', write_termination='\n')
//   print(m.query('*IDN?'), m.query('MEAS?'))
//   m.write('MEAS:MODE DCV')
//   wave = m.query_binary_values('WAVE?', datatype='B', container=bytes)
//
// Each line is one device command (several may be joined with ";").
// Following SCPI, only queries (a "?" in the command) are answered; the
// meter's "OK" to other commands is swallowed and its errors go to the error
// queue (SYST:ERR?). Block replies (WAVE?, BODE?, SCREENSHOT?) come back as
// IEEE 488.2 definite-length blocks "#<n><len><data>\n", like the USB port.
// Local commands: *CLS, *OPC?, SYST:ERR?. One command runs at a time for all
// clients; listens on 127.0.0.1 unless the user allows the network.
const net = require('net');

const BLOCK_QUERIES = /^(WAVE|BODE|SCREENSHOT|SCREENSHOT:RLE)\?$/i;
const MAX_LINE = 95;
const MAX_ERRORS = 20;

function ieeeBlock(bytes) {
  const len = String(bytes.length);
  return Buffer.concat([Buffer.from(`#${len.length}${len}`), Buffer.from(bytes), Buffer.from('\n')]);
}

// runCommand(text, {binary}) -> Promise<string | Uint8Array>; rejects with the
// device error text (without "ERR ").
function createScpiServer({ runCommand, maxClients = 8 }) {
  let server = null;
  const clients = new Set();
  let chain = Promise.resolve();   // one command in flight for everybody

  const serial = (fn) => {
    const p = chain.then(fn, fn);
    chain = p.catch(() => {});
    return p;
  };

  function attach(socket) {
    if (clients.size >= maxClients) {
      socket.end('ERR too many clients\n');
      return;
    }
    const state = { errors: [], buf: '' };
    clients.add(socket);
    socket.setNoDelay(true);
    let work = Promise.resolve();
    const pushError = (code, text) => {
      state.errors.push(`${code},"${String(text).replace(/"/g, "'")}"`);
      if (state.errors.length > MAX_ERRORS) state.errors.shift();
    };
    const write = (data) => {
      if (!socket.destroyed) socket.write(data);
    };

    async function one(command) {
      const c = command.trim();
      if (!c) return;
      const upper = c.toUpperCase();
      if (upper === '*CLS') {
        state.errors = [];
        return;
      }
      if (upper === '*OPC?') {
        await serial(async () => {});
        write('1\n');
        return;
      }
      if (upper === 'SYST:ERR?' || upper === 'SYSTEM:ERROR?' || upper === 'SYST:ERR:NEXT?') {
        write(`${state.errors.shift() || '0,"No error"'}\n`);
        return;
      }
      if (/^BOOTLOADER/i.test(c)) {
        pushError(-221, 'BOOTLOADER is not allowed over the network');
        if (c.includes('?')) write('ERR not allowed\n');
        return;
      }
      if (c.length > MAX_LINE || /[\x00-\x1f]/.test(c)) {
        pushError(-112, 'command too long or not printable');
        if (c.includes('?')) write('ERR bad command\n');
        return;
      }
      const query = c.includes('?');
      const binary = BLOCK_QUERIES.test(c);
      try {
        const reply = await serial(() => runCommand(c, { binary }));
        if (!query) return;
        if (binary) write(ieeeBlock(reply));
        else write(`${String(reply).replace(/[\r\n]+/g, ' ')}\n`);
      } catch (e) {
        pushError(-200, e.message);
        if (query) write(`ERR ${e.message}\n`);
      }
    }

    socket.on('data', (chunk) => {
      state.buf += chunk.toString('latin1');
      if (state.buf.length > 4096 && !/[\r\n]/.test(state.buf)) {
        state.buf = '';
        pushError(-112, 'line too long');
        return;
      }
      let nl;
      while ((nl = state.buf.search(/[\r\n]/)) >= 0) {
        const line = state.buf.slice(0, nl);
        state.buf = state.buf.slice(nl + 1);
        for (const part of line.split(';')) work = work.then(() => one(part));
      }
    });
    socket.on('error', () => {});
    socket.on('close', () => clients.delete(socket));
  }

  return {
    get running() {
      return !!server;
    },
    get clients() {
      return clients.size;
    },
    async start(port = 5025, { network = false } = {}) {
      await this.stop();
      server = net.createServer(attach);
      const host = network ? '0.0.0.0' : '127.0.0.1';
      await new Promise((resolve, reject) => {
        server.once('error', reject);
        server.listen(port, host, resolve);
      }).catch((e) => {
        server = null;
        throw e;
      });
      return { host, port: server.address().port, network };
    },
    async stop() {
      for (const c of clients) c.destroy();
      clients.clear();
      if (!server) return;
      const s = server;
      server = null;
      await new Promise((r) => s.close(r));
    },
  };
}

module.exports = { createScpiServer, ieeeBlock };
