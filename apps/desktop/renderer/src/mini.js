// Always-on-top mini window: the reading the main window publishes.
import { describeReading } from './meter.js';

const $ = (id) => document.getElementById(id);

window.mini.onState((s) => {
  const r = s.connected ? s.reading?.raw : null;
  if (!r) {
    $('mode').textContent = s.connected ? '—' : 'NO DEVICE';
    $('value').textContent = '----';
    $('unit').textContent = '';
    $('aux').textContent = '';
    $('flags').textContent = '';
    return;
  }
  const d = describeReading(r);
  $('mode').textContent = d.title;
  $('value').textContent = d.text;
  $('value').className = d.tone || '';
  $('unit').textContent = d.unit;
  $('flags').textContent = [r.flags.hold && 'HOLD', r.flags.rel && 'REL', r.flags.lock && 'LOCK'].filter(Boolean).join(' ');
  $('aux').textContent = d.aux?.key === 'db' ? `${d.aux.args.dbv.toFixed(2)} dBV` : (s.reading?.alarm || '');
});
$('close').addEventListener('click', () => window.mini.close());
