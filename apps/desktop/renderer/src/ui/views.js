// The view tabs. DMM / SCOPE / GEN also switch the meter to that screen
// (the waveform is only captured on the oscilloscope screen); the meter's own
// screen is marked with a dot.
import { $ } from './dom.js';

export class Views {
  constructor({ onShow, setScreen }) {
    this.current = 'DMM';
    this.onShow = onShow;
    this.setScreen = setScreen;
    this.deviceScreen = '';
    this.requested = null;   // {screen, until}: a switch we asked the meter for
    $('viewTabs').querySelectorAll('button').forEach((b) => {
      b.addEventListener('click', () => this.select(b.dataset.view));
    });
  }

  // Shows a view and moves the meter to the matching screen.
  select(view) {
    this.show(view);
    const screen = ['DMM', 'SCOPE', 'GEN'].includes(view) ? view : null;
    if (screen && screen !== this.deviceScreen) {
      this.requested = { screen, until: Date.now() + 2000 };
      this.setScreen(screen);
    }
  }

  show(view) {
    if (!view) return;
    this.current = view;
    document.body.dataset.view = view;
    document.querySelectorAll('main.view').forEach((m) => {
      m.hidden = m.dataset.view !== view;
    });
    $('viewTabs').querySelectorAll('button').forEach((b) => b.classList.toggle('on', b.dataset.view === view));
    this.onShow(view);
  }

  // The meter changed its screen (buttons on the device): follow it when one
  // of the screen views is shown.
  deviceChanged(screen) {
    this.deviceScreen = screen;
    $('viewTabs').querySelectorAll('button').forEach((b) => b.classList.toggle('dev', b.dataset.screen === screen));
    // A poll answered before our own SCREEN command was applied.
    if (this.requested && Date.now() < this.requested.until && screen !== this.requested.screen) return;
    this.requested = null;
    if (['DMM', 'SCOPE', 'GEN'].includes(this.current) && ['DMM', 'SCOPE', 'GEN'].includes(screen) && screen !== this.current) {
      this.show(screen);
    }
  }
}
