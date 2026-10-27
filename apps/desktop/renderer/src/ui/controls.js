// HOLD / REL / LOCK toggles and the statistics panel.
import { $, setText } from './dom.js';
import { unitInfo } from '../units.js';

export function renderToggles(flags) {
  $('holdBtn').classList.toggle('on', !!flags?.hold);
  $('relBtn').classList.toggle('on', !!flags?.rel);
  $('lockBtn').classList.toggle('on', !!flags?.lock);
}

export function renderStats(stats) {
  const fmt = (x) => (stats && x !== '' ? `${x} ${unitInfo(stats.unit).text}`.trim() : '—');
  setText($('statMin'), fmt(stats?.min));
  setText($('statAvg'), fmt(stats?.avg));
  setText($('statMax'), fmt(stats?.max));
  setText($('statN'), String(stats?.count ?? 0));
}
