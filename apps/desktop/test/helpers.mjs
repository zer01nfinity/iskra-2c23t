// Test doubles: a scriptable Web Serial-like port.
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';

const enc = new TextEncoder();

// respond(line) -> string | Uint8Array | {delayMs, reply} | null (no reply)
export function fakePort(respond, { info = { usbVendorId: 0x2e3c, usbProductId: 0x5720 } } = {}) {
  let controller = null;
  let rx = '';
  const port = {
    opened: 0,
    written: [],
    readable: null,
    writable: null,
    failWrites: false,
    getInfo: () => info,
    push(bytes) {
      try {
        controller?.enqueue(typeof bytes === 'string' ? enc.encode(bytes) : bytes);
      } catch {
        /* the port was closed or unplugged meanwhile */
      }
    },
    async open() {
      port.opened += 1;
      port.readable = new ReadableStream({ start: (c) => (controller = c) });
      port.writable = makeWritable();
    },
  };
  // Like Web Serial, a failed write errors the stream and a new one replaces it.
  function makeWritable() {
    return new WritableStream({
      write(chunk) {
          if (port.failWrites) {
            port.writable = makeWritable();
            throw new Error('write failed');
          }
          rx += new TextDecoder().decode(chunk);
          let nl;
          while ((nl = rx.indexOf('\n')) >= 0) {
            const line = rx.slice(0, nl);
            rx = rx.slice(nl + 1);
            port.written.push(line);
            let r = respond(line);
            let delay = 1;
            if (r && typeof r === 'object' && 'reply' in r) {
              delay = r.delayMs;
              r = r.reply;
            }
            if (r !== null && r !== undefined) setTimeout(() => port.push(r), delay);
          }
        },
      });
  }
  Object.assign(port, {
    async close() {
      try {
        controller?.close();
      } catch {
        /* closed */
      }
      port.readable = null;
    },
    unplug() {
      controller?.error(new Error('device lost'));
      port.readable = null;
    },
  });
  return port;
}

export const IDN = 'OpenScope,F2C23T,HW4.0,v2026.10.1-u7';

// Golden replies shared with the firmware test (tests/fixtures/remote_replies.txt).
export function fixture() {
  const path = fileURLToPath(new URL('../../../tests/fixtures/remote_replies.txt', import.meta.url));
  const out = {};
  for (const line of readFileSync(path, 'utf8').split('\n')) {
    if (!line || line.startsWith('#')) continue;
    const [cmd, reply] = line.split('\t');
    out[cmd] = reply;
  }
  return out;
}

export const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
