// Transient notification at the bottom of the window.
import { $ } from './dom.js';

let timer = 0;

export function toast(text, { error = false } = {}) {
  const el = $('toast');
  el.textContent = text;
  el.className = `toast${error ? ' err' : ''}`;
  el.hidden = false;
  clearTimeout(timer);
  timer = setTimeout(() => {
    el.hidden = true;
  }, error ? 5000 : 3200);
}
