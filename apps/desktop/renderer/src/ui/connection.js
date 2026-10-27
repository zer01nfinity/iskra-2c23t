// Connection button in the title bar and the enabled state of the controls.
import { $, setText } from './dom.js';

const DEVICE_CONTROLS = ['shotBtn', 'bootBtn', 'statsReset', 'holdBtn', 'relBtn', 'lockBtn'];

export function renderConnection({ state, idn, demo }, t) {
  const on = state === 'on';
  $('connBtn').className = `conn${on ? ' ok' : state === 'connecting' ? ' busy' : ''}`;
  setText($('connText'), on ? t(demo ? 'demo' : 'connected') : state === 'connecting' ? t('connecting') : t('disconnected'));
  $('connBtn').title = on ? idn?.version || '' : t('connectHint');
  setText($('idn'), idn ? `${idn.hw} · ${idn.version}` : '');
  document.body.classList.toggle('disconnected', !on);
  for (const id of DEVICE_CONTROLS) $(id).disabled = !on;
  document.querySelectorAll('#modeGrid button, #screenTabs button').forEach((b) => {
    b.disabled = !on;
  });
}

export function renderScreenTabs(screen) {
  document.querySelectorAll('#screenTabs button').forEach((b) => b.classList.toggle('on', b.dataset.screen === screen));
}
