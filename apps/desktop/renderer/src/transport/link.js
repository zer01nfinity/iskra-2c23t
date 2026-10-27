// Request/response link over a Web Serial-like port ({open, close, readable,
// writable}). One command at a time; replies are matched by order, so after
// a timeout the link resynchronises before the next command (a late reply
// would otherwise be taken as the answer to the following one).

import { FrameDecoder, ProtocolError } from '../protocol/framing.js';
import { checkCommand } from '../protocol/commands.js';

export class LinkClosedError extends Error {
  constructor() {
    super('link closed');
  }
}
export class TimeoutError extends Error {}

const encoder = new TextEncoder();
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

export class Link {
  constructor(port, { lineTimeoutMs = 2500, blockIdleMs = 4000, quietMs = 150 } = {}) {
    this.port = port;
    this.opts = { lineTimeoutMs, blockIdleMs, quietMs };
    this.decoder = new FrameDecoder();
    this.waiter = null;
    this.queue = Promise.resolve();
    this.closed = false;
    this.needsResync = false;
    this.lastRx = 0;
    this.onclose = null;
    this.onstream = null;   // MEAS:STREAM readings: lines starting with "="
  }

  async open() {
    await this.port.open({ baudRate: 115200, bufferSize: 16384 });
    this.writer = this.port.writable.getWriter();
    this.readLoop();
    this.needsResync = true;   // whatever an earlier session left in the pipe
  }

  async readLoop() {
    while (!this.closed) {
      const readable = this.port.readable;
      if (!readable) break;
      this.reader = readable.getReader();
      try {
        for (;;) {
          const { value, done } = await this.reader.read();
          if (done) break;
          if (value && value.length) {
            this.lastRx = Date.now();
            this.decoder.push(value);
            this.pump();
          }
        }
      } catch {
        // Non-fatal stream errors (framing, overrun) replace port.readable;
        // a lost device ends with readable === null.
        this.needsResync = true;
      } finally {
        try {
          this.reader.releaseLock();
        } catch {
          /* already released */
        }
        this.reader = null;
      }
      if (!this.port.readable) break;
    }
    this.shutdown(new LinkClosedError());
  }

  pump() {
    // Stream lines arrive only between replies, so they are always at the
    // front of the buffer, also while a block is awaited.
    while (this.decoder.length && this.decoder.view()[0] === 0x3d) {
      const line = this.decoder.takeLine();
      if (line === undefined) return;
      this.onstream?.(line.slice(1));
    }
    const w = this.waiter;
    if (!w) {
      return;
    }
    const res = w.binary ? this.decoder.takeBlock() : this.decoder.takeLine();
    if (res === undefined) {
      if (w.binary && this.decoder.length) w.progress = Date.now();
      return;
    }
    this.finish(res instanceof ProtocolError ? res : null, res);
  }

  finish(err, value) {
    const w = this.waiter;
    if (!w) return;
    this.waiter = null;
    clearTimeout(w.timer);
    if (err) w.reject(err);
    else w.resolve(value);
  }

  armTimer(w, text) {
    const check = () => {
      if (this.waiter !== w) return;
      const idleFor = Date.now() - w.progress;
      const limit = w.binary ? this.opts.blockIdleMs : this.opts.lineTimeoutMs;
      if (idleFor >= limit) {
        this.needsResync = true;
        this.finish(new TimeoutError(`timeout: ${text}`));
      } else {
        w.timer = setTimeout(check, limit - idleFor);
      }
    };
    w.timer = setTimeout(check, w.binary ? this.opts.blockIdleMs : this.opts.lineTimeoutMs);
  }

  // Sends `text` (unless null) and waits for the next line or block.
  exchange(text, binary) {
    return new Promise((resolve, reject) => {
      if (this.closed) {
        reject(new LinkClosedError());
        return;
      }
      const w = { binary, resolve, reject, progress: Date.now() };
      this.waiter = w;
      this.armTimer(w, text || 'reply');
      if (text === null) {
        this.pump();
        return;
      }
      this.writer.write(encoder.encode(`${text}\n`)).then(
        () => this.pump(),
        (err) => {
          this.needsResync = true;
          this.renewWriter();
          this.finish(err);
        },
      );
    });
  }

  // A failed write leaves the stream errored; Web Serial then offers a fresh
  // port.writable while the port stays open.
  renewWriter() {
    try {
      this.writer.releaseLock();
    } catch {
      /* already released */
    }
    if (this.port.writable) this.writer = this.port.writable.getWriter();
  }

  // Drops stale bytes until the line has been quiet, then waits for a fresh
  // *IDN? reply so the next answer belongs to the next command.
  async resync() {
    const deadline = Date.now() + 3000;
    this.decoder.clear();
    while (Date.now() < deadline && Date.now() - this.lastRx < this.opts.quietMs) {
      await sleep(this.opts.quietMs / 3);
      this.decoder.clear();
    }
    this.decoder.clear();
    // One *IDN?; lines before its reply are leftovers of earlier commands.
    let line = await this.exchange('*IDN?', false);
    while (!line.startsWith('OpenScope,')) {
      if (Date.now() >= deadline) {
        throw new TimeoutError('no response from the device');
      }
      line = await this.exchange(null, false);
    }
    this.needsResync = false;
    return line;
  }

  // Sends one command; resolves with the reply line, or the block bytes when
  // `binary` is set. "ERR ..." lines resolve as text (callers decide).
  cmd(text, { binary = false } = {}) {
    checkCommand(text);
    const run = async () => {
      if (this.closed) throw new LinkClosedError();
      if (this.needsResync) await this.resync();
      return this.exchange(text, binary);
    };
    const p = this.queue.then(run, run);
    this.queue = p.catch(() => {});
    return p;
  }

  shutdown(err) {
    if (this.closed) return;
    this.closed = true;
    this.finish(err);
    const cb = this.onclose;
    this.onclose = null;
    if (cb) cb(err);
  }

  async close() {
    this.closed = true;
    this.finish(new LinkClosedError());
    try {
      await this.reader?.cancel();
    } catch {
      /* port already gone */
    }
    try {
      this.writer?.releaseLock();
    } catch {
      /* write still pending */
    }
    try {
      await this.port.close();
    } catch {
      /* already closed */
    }
  }
}
