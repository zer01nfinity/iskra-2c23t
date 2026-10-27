// Connection state machine and polling: off -> connecting -> on -> off.
// One connection attempt at a time; readings and state changes are emitted
// as events for the views. Firmware u8+ pushes readings (MEAS:STREAM); older
// firmware is polled with MEAS:ALL?.

import { Link } from './transport/link.js';
import { OPENSCOPE_PID, OPENSCOPE_VID, pickPort } from './transport/ports.js';
import { arbUpload, cmd } from './protocol/commands.js';
import {
  capabilities, isError, parseArb, parseBode, parseGen, parseIdn, parseLog, parseMeas, parseMeasAll, parseStats, parseSys, parseWave,
} from './protocol/replies.js';
import { decodeBmp, decodeRle565 } from './protocol/image.js';

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

export class Session {
  // serial: navigator.serial-like ({getPorts, requestPort}); demoPort: () => port
  constructor({ serial = null, demoPort = null, pollMs = 220, linkOptions = {} } = {}) {
    this.serial = serial;
    this.demoPort = demoPort;
    this.pollMs = pollMs;
    this.linkOptions = linkOptions;
    this.state = 'off';
    this.link = null;
    this.idn = null;
    this.caps = capabilities(null);
    this.screen = '';
    this.handlers = {};
    this.connecting = null;
    this.streaming = false;
  }

  on(event, fn) {
    (this.handlers[event] ||= []).push(fn);
    return this;
  }

  emit(event, ...args) {
    for (const fn of this.handlers[event] || []) fn(...args);
  }

  setState(state) {
    if (this.state === state) return;
    this.state = state;
    this.emit('state', state);
  }

  get demo() {
    return !!this.demoPort;
  }

  // Resolves to true when connected. Concurrent calls share one attempt.
  connect({ interactive = false } = {}) {
    if (this.state === 'on') return Promise.resolve(true);
    if (!this.connecting) {
      this.connecting = this.attempt(interactive).finally(() => {
        this.connecting = null;
      });
    }
    return this.connecting;
  }

  async findPort(interactive) {
    if (this.demoPort) return this.demoPort();
    if (!this.serial) throw new Error('Web Serial unavailable');
    const known = pickPort(await this.serial.getPorts());
    if (known || !interactive) return known;
    return this.serial.requestPort({ filters: [{ usbVendorId: OPENSCOPE_VID, usbProductId: OPENSCOPE_PID }] });
  }

  async attempt(interactive) {
    const port = await this.findPort(interactive).catch((e) => {
      if (interactive) this.emit('error', e);
      return null;
    });
    if (!port) return false;
    this.setState('connecting');
    const link = new Link(port, this.linkOptions);
    try {
      await link.open();
      const idn = parseIdn(await link.cmd(cmd.idn()));
      if (!idn) throw new Error('not an OpenScope device');
      this.idn = idn;
      this.caps = capabilities(idn);
    } catch (e) {
      await link.close();
      this.setState('off');
      if (interactive) this.emit('error', e);
      return false;
    }
    this.link = link;
    link.onclose = () => this.dropped(link, true);
    this.streaming = false;
    if (this.caps.u8) {
      link.onstream = (line) => {
        const r = parseMeasAll(line);
        if (r && this.link === link) this.emit('reading', r, Date.now());
      };
      try {
        this.streaming = !isError(await link.cmd(cmd.stream(true)));
      } catch {
        this.streaming = false;   // fall back to polling
      }
    }
    this.setState('on');
    this.pollLoop(link);
    return true;
  }

  dropped(link, lost) {
    if (this.link !== link) return;
    this.link = null;
    this.idn = null;
    this.screen = '';
    this.setState('off');
    if (lost) this.emit('lost');
  }

  async disconnect() {
    const link = this.link;
    if (!link) return;
    this.dropped(link, false);
    await link.close();
  }

  async pollLoop(link) {
    let i = 0;
    while (this.link === link && !link.closed) {
      const started = Date.now();
      try {
        if (this.streaming) {
          await this.pollStreaming(link, i);
          i += 1;
          await sleep(Math.max(0, 500 - (Date.now() - started)));
          continue;
        }
        if (i % 8 === 0) {
          const s = await link.cmd(cmd.screen());
          if (!isError(s) && s !== this.screen) {
            this.screen = s;
            this.emit('screen', s);
          }
        }
        if (i % 40 === 0 && this.caps.rawAndSys) {
          const sys = parseSys(await link.cmd(cmd.sys()));
          if (sys) this.emit('system', sys);
        }
        const r = this.caps.measAll ? parseMeasAll(await link.cmd(cmd.measAll())) : await this.readLegacy(link);
        if (r) this.emit('reading', r, Date.now());
      } catch (e) {
        if (link.closed) break;
        this.emit('warning', e);   // timeouts: the link resynchronises itself
      }
      i += 1;
      await sleep(Math.max(0, this.pollMs - (Date.now() - started)));
    }
  }

  // With the stream on, readings arrive by themselves; the screen (and, off
  // the multimeter, the "not on DMM" state) and SYS? are still polled.
  async pollStreaming(link, i) {
    const s = await link.cmd(cmd.screen());
    if (!isError(s) && s !== this.screen) {
      this.screen = s;
      this.emit('screen', s);
    }
    if (this.screen !== 'DMM') {
      const r = parseMeasAll(await link.cmd(cmd.measAll()));
      if (r) this.emit('reading', r, Date.now());
    }
    if (i % 20 === 0) {
      const sys = parseSys(await link.cmd(cmd.sys()));
      if (sys) this.emit('system', sys);
    }
  }

  // Firmware before u3: MEAS? + MEAS:STAT?.
  async readLegacy(link) {
    const m = parseMeas(await link.cmd(cmd.meas()));
    const st = parseStats(await link.cmd(cmd.stats()));
    if (!m) return null;
    if (!m.mode) m.mode = (await link.cmd(cmd.mode())) || '';
    return { ...m, stats: st, dmm: this.screen === 'DMM' };
  }

  // Sends a command; resolves with the reply, rejects with the ERR text.
  async send(text) {
    if (!this.link) throw new Error('not connected');
    const reply = await this.link.cmd(text);
    if (isError(reply)) throw new Error(reply.replace(/^ERR\s*/, ''));
    return reply;
  }

  async block(text) {
    if (!this.link) throw new Error('not connected');
    return this.link.cmd(text, { binary: true });
  }

  // The device screen as {width, height, rgba}; compressed transfer on u8+.
  async screenshot() {
    if (this.caps.u8) return decodeRle565(await this.block(cmd.screenshotRle()));
    return decodeBmp(await this.block(cmd.screenshot()));
  }

  async wave() {
    const data = await this.block(cmd.wave());
    const w = parseWave(new TextDecoder().decode(data));
    if (!w) throw new Error('bad waveform data');
    return { ...w, csv: data };
  }

  async bode() {
    const data = await this.block(cmd.bode());
    return { points: parseBode(new TextDecoder().decode(data)) || [], csv: data };
  }

  async gen() {
    return parseGen(await this.send(cmd.gen()));
  }

  async deviceLog(action, seconds = 1) {
    if (action === 'start') await this.send(cmd.logStart(seconds));
    if (action === 'stop') await this.send(cmd.logStop());
    return parseLog(await this.send(cmd.log()));
  }

  // Arbitrary waveform upload (u9): 0..255 samples; `save` also stores it as
  // ARB_nn.CSV on the meter's drive. Resolves with the saved name or ''.
  async uploadArb(bytes, { save = false, onProgress = null } = {}) {
    if (!this.caps.u9) throw new Error('firmware u9 or newer needed');
    const lines = arbUpload(bytes);
    for (let k = 0; k < lines.length; k++) {
      await this.send(lines[k]);
      onProgress?.((k + 1) / lines.length);
    }
    if (!save) return '';
    const reply = await this.send(cmd.arbSave());
    return reply.replace(/^OK\s*/, '');
  }

  async arb() {
    return parseArb(await this.send(cmd.arb()));
  }

  async enterBootloader() {
    if (!this.caps.bootloader) throw new Error('unsupported');
    const reply = await this.send(cmd.bootloader());
    await this.disconnect();
    return reply;
  }
}
