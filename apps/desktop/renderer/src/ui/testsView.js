// Test scripts tab: editor, run / stop, live results, CSV report.
import { $, el, setText } from './dom.js';
import { parseScript, reportCsv, runScript } from '../testscript.js';
import { fileStamp } from '../logger.js';
import { toBase, unitInfo } from '../units.js';

const EXAMPLE = `# Example: a 5 V supply rail and a 10 kΩ pull-up
note "board under test"
mode DCV
wait 1s
expect 4.9..5.1 V within 3s

mode RES
expect 10k ±5% Ω within 4s

# signal path: the generator into CH1
gen wave SINE
gen freq 1k
gen amp 1.0
gen out on
wait 300ms
gen out off
`;
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

export class TestsView {
  constructor({ session, t, toast, save, storage }) {
    this.session = session;
    this.t = t;
    this.toast = toast;
    this.save = save;
    this.storage = storage;
    this.running = false;
    this.abort = false;
    this.waiters = [];
    this.results = [];
    let text = null;
    try {
      text = storage?.getItem('testScript');
    } catch {
      /* storage blocked */
    }
    $('testScript').value = text || EXAMPLE;
    $('testScript').addEventListener('input', () => {
      try {
        storage?.setItem('testScript', $('testScript').value);
      } catch {
        /* storage blocked */
      }
    });
    $('testRunBtn').addEventListener('click', () => this.run());
    $('testStopBtn').addEventListener('click', () => {
      this.abort = true;
    });
    $('testSaveBtn').addEventListener('click', async () => {
      const p = await this.save(`openscope-test-${fileStamp()}.txt`, $('testScript').value, [{ name: 'Text', extensions: ['txt'] }]);
      if (p) this.toast(`${this.t('shotSaved')}: ${p}`);
    });
    $('testReportBtn').addEventListener('click', async () => {
      if (!this.results.length) return;
      const csv = reportCsv(this.results, { date: new Date().toISOString(), device: this.session.idn?.version || '' });
      const p = await this.save(`openscope-report-${fileStamp()}.csv`, csv, [{ name: 'CSV', extensions: ['csv'] }]);
      if (p) this.toast(`${this.t('shotSaved')}: ${p}`);
    });
    this.renderButtons();
  }

  // Every reading of the session (main.js forwards them).
  onReading(r) {
    const w = this.waiters;
    this.waiters = [];
    const v = toBase(r.value, r.unit);
    const item = { value: r.value, v, base: v === null ? '' : unitInfo(r.unit).base, dmm: r.dmm };
    for (const fn of w) fn(item);
  }

  nextReading(timeoutMs) {
    return new Promise((resolve) => {
      const timer = setTimeout(() => {
        this.waiters = this.waiters.filter((f) => f !== done);
        resolve(null);
      }, timeoutMs);
      const done = (item) => {
        clearTimeout(timer);
        resolve(item);
      };
      this.waiters.push(done);
    });
  }

  renderButtons() {
    $('testRunBtn').disabled = this.running || this.session.state !== 'on';
    $('testStopBtn').disabled = !this.running;
  }

  row(r) {
    return el('tr', { class: r.status },
      el('td', { textContent: String(r.line) }),
      el('td', { textContent: r.src || '' }),
      el('td', { textContent: r.status === 'pass' ? this.t('pass') : r.status === 'fail' ? this.t('fail') : r.status }),
      el('td', { textContent: r.detail || '' }));
  }

  async run() {
    const { steps, errors } = parseScript($('testScript').value);
    const body = $('testResults').tBodies[0];
    body.replaceChildren();
    if (errors.length) {
      for (const e of errors) body.appendChild(this.row({ line: e.line, src: '', status: 'error', detail: e.msg }));
      setText($('testSummary'), this.t('scriptErrors'));
      return;
    }
    this.running = true;
    this.abort = false;
    this.results = [];
    this.renderButtons();
    setText($('testSummary'), this.t('testsRunning'));
    const ctx = {
      send: (c) => this.session.send(c),
      nextReading: (ms) => this.nextReading(ms),
      sleep,
      aborted: () => this.abort || this.session.state !== 'on',
    };
    const res = await runScript(steps, ctx, (r) => {
      this.results.push(r);
      body.appendChild(this.row(r));
    });
    this.running = false;
    this.renderButtons();
    const verdict = res.failed ? this.t('fail') : this.t('pass');
    setText($('testSummary'), `${this.t('testsDone')}: ${verdict} · ${res.passed} ✓ · ${res.failed} ✗`);
  }
}
