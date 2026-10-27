// Recording controls.
import { $, setText } from './dom.js';

export function renderLog(recorder, t) {
  $('recBtn').classList.toggle('on', recorder.active);
  setText($('recText'), recorder.active ? t('stop') : t('record'));
  setText($('logCount'), String(recorder.count));
  const s = recorder.durationS();
  setText($('logTime'), `${String(Math.floor(s / 60)).padStart(2, '0')}:${String(s % 60).padStart(2, '0')}`);
}
