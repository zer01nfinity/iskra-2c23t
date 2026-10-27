// Connection button in the title bar and the enabled state of the controls.
import { $, setText } from './dom.js';

const DEVICE_CONTROLS = [
  'statsReset', 'holdBtn', 'relBtn', 'lockBtn', 'scopeRunBtn', 'scopeLiveBtn', 'scopeGrabBtn', 'genApplyBtn', 'genOutBtn',
  'mirrorLiveBtn', 'mirrorShotBtn', 'bootBtn',
];

export function renderConnection({ state, idn, demo }, t) {
  const on = state === 'on';
  $('connBtn').className = `conn${on ? ' ok' : state === 'connecting' ? ' busy' : ''}`;
  setText($('connText'), on ? t(demo ? 'demo' : 'connected') : state === 'connecting' ? t('connecting') : t('disconnected'));
  $('connBtn').title = on ? idn?.version || '' : t('connectHint');
  document.body.classList.toggle('disconnected', !on);
  for (const id of DEVICE_CONTROLS) $(id).disabled = !on;
  document.querySelectorAll('#modeGrid button, #waveGrid button, .face button, #genPresets button').forEach((b) => {
    b.disabled = !on;
  });
}
