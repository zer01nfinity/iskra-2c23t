// Virtual front panel: the meter's screen mirrored live, with its buttons.
// A press longer than LONG_MS sends the long-press event like the real keys.
import { $, setText } from './dom.js';
import { LONG_KEYS, cmd } from '../protocol/commands.js';
import { fileStamp } from '../logger.js';

const LONG_MS = 700;
const KEYBOARD = {
  ArrowUp: 'UP', ArrowDown: 'DOWN', ArrowLeft: 'LEFT', ArrowRight: 'RIGHT', Enter: 'OK', Escape: 'MENU',
  1: 'F1', 2: 'F2', 3: 'F3', 4: 'F4', a: 'AUTO', s: 'SAVE', c: 'CH1', v: 'CH2',
};
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

export class PanelView {
  constructor({ session, t, toast, save }) {
    this.session = session;
    this.t = t;
    this.toast = toast;
    this.save = save;
    this.visible = false;
    this.live = false;
    this.image = null;
    this.frames = [];
    document.querySelectorAll('.face button[data-key]').forEach((b) => this.bindKey(b));
    $('mirrorLiveBtn').addEventListener('click', () => this.setLive(!this.live));
    $('mirrorShotBtn').addEventListener('click', () => this.grab());
    $('mirrorSaveBtn').addEventListener('click', () => this.savePng());
    window.addEventListener('keydown', (e) => {
      if (!this.visible || e.repeat || /INPUT|TEXTAREA|SELECT/.test(document.activeElement?.tagName || '')) return;
      const key = KEYBOARD[e.key] || KEYBOARD[e.key?.toLowerCase()];
      if (!key) return;
      e.preventDefault();
      this.press(key, e.shiftKey && LONG_KEYS.has(key));
    });
  }

  bindKey(button) {
    let timer = 0;
    let longSent = false;
    const key = button.dataset.key;
    button.addEventListener('pointerdown', (e) => {
      button.setPointerCapture(e.pointerId);
      button.classList.add('down');
      longSent = false;
      if (LONG_KEYS.has(key)) {
        timer = setTimeout(() => {
          longSent = true;
          this.press(key, true);
        }, LONG_MS);
      }
    });
    const up = () => {
      clearTimeout(timer);
      button.classList.remove('down');
      if (!longSent) this.press(key, false);
      longSent = true;
    };
    button.addEventListener('pointerup', up);
    button.addEventListener('pointercancel', () => {
      clearTimeout(timer);
      button.classList.remove('down');
      longSent = true;
    });
  }

  async press(key, long) {
    if (this.session.state !== 'on') return;
    try {
      await this.session.send(cmd.key(key, long));
      if (!this.live) {
        await sleep(150);
        await this.grab();
      }
    } catch (e) {
      this.toast(`${this.t('err')}: ${e.message}`, { error: true });
    }
  }

  show(visible) {
    this.visible = visible;
    if (visible && this.session.state === 'on') this.setLive(true);
    if (!visible) this.setLive(false);
  }

  setLive(on) {
    this.live = on && this.session.state === 'on';
    $('mirrorLiveBtn').classList.toggle('on', this.live);
    if (this.live && !this.loop) this.loop = this.liveLoop().finally(() => (this.loop = null));
  }

  async liveLoop() {
    while (this.live && this.visible && this.session.state === 'on') {
      if (!(await this.grab(true))) break;
      await sleep(60);
    }
    this.setLive(false);
  }

  async grab(quiet = false) {
    try {
      const img = await this.session.screenshot();
      this.image = img;
      const c = $('mirror');
      c.width = img.width;
      c.height = img.height;
      c.getContext('2d').putImageData(new ImageData(img.rgba, img.width, img.height), 0, 0);
      const now = performance.now();
      this.frames.push(now);
      while (this.frames.length > 1 && now - this.frames[0] > 3000) this.frames.shift();
      const fps = this.frames.length > 1 ? (this.frames.length - 1) / ((now - this.frames[0]) / 1000) : 0;
      setText($('mirrorInfo'), `${fps.toFixed(1)} fps`);
      return true;
    } catch (e) {
      if (!quiet) this.toast(`${this.t('err')}: ${e.message}`, { error: true });
      return false;
    }
  }

  async savePng() {
    if (!this.image) await this.grab();
    if (!this.image) return;
    const blob = await new Promise((r) => $('mirror').toBlob(r, 'image/png'));
    const p = await this.save(`openscope-${fileStamp()}.png`, new Uint8Array(await blob.arrayBuffer()), [{ name: 'PNG', extensions: ['png'] }]);
    if (p) this.toast(`${this.t('shotSaved')}: ${p}`);
  }
}
