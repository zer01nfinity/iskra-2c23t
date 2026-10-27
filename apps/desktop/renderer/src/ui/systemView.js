// System tab: device details, the logger on the meter, firmware update, the
// local API, the SCPI socket, MQTT and the mini window.
import { $, el, setText } from './dom.js';

function kv(container, rows) {
  container.replaceChildren(...rows.flatMap(([k, v]) => [el('span', { class: 'k', textContent: k }), el('span', { class: 'v', textContent: v })]));
}

export class SystemView {
  constructor({ session, t, toast, desktop, storage, onBeforeFlash }) {
    this.session = session;
    this.t = t;
    this.toast = toast;
    this.desktop = desktop;
    this.storage = storage;
    this.onBeforeFlash = onBeforeFlash;
    this.visible = false;
    this.system = null;
    this.firmware = null;
    this.api = { running: false };
    this.scpi = { running: false };
    this.mqtt = { state: 'off', error: '', sent: 0 };
    $('devLogStart').addEventListener('click', () => this.deviceLog('start'));
    $('devLogStop').addEventListener('click', () => this.deviceLog('stop'));
    $('fwPickBtn').addEventListener('click', () => this.pickFirmware());
    $('fwFlashBtn').addEventListener('click', () => this.flash());
    $('apiOn').addEventListener('change', () => this.configureApi());
    $('apiControl').addEventListener('change', () => this.configureApi());
    $('miniBtn2').addEventListener('click', () => desktop.toggleMini());
    $('scpiOn').addEventListener('change', () => this.configureScpi());
    $('scpiNetwork').addEventListener('change', () => this.configureScpi());
    $('mqttOn').addEventListener('change', () => this.configureMqtt());
    desktop.onMqttStatus?.((st) => {
      this.mqtt = st;
      this.renderMqtt();
    });
    try {
      const saved = JSON.parse(storage?.getItem('api') || '{}');
      if (saved.port) $('apiPort').value = saved.port;
      $('apiControl').checked = !!saved.allowControl;
      if (saved.enabled) {
        $('apiOn').checked = true;
        this.configureApi();
      }
    } catch {
      /* storage blocked */
    }
    this.restore('scpi', (c) => {
      if (c.port) $('scpiPort').value = c.port;
      $('scpiNetwork').checked = !!c.network;
      if (c.enabled) {
        $('scpiOn').checked = true;
        this.configureScpi();
      }
    });
    // the MQTT password is not stored: the broker is started by hand when one is needed
    this.restore('mqtt', (c) => {
      for (const [id, k] of [['mqttHost', 'host'], ['mqttPort', 'port'], ['mqttPrefix', 'prefix'], ['mqttUser', 'username']]) if (c[k]) $(id).value = c[k];
      $('mqttTls').checked = !!c.tls;
      $('mqttRetain').checked = !!c.retain;
      if (c.enabled && !c.username) {
        $('mqttOn').checked = true;
        this.configureMqtt();
      }
    });
    this.renderApi();
  }

  restore(key, apply) {
    try {
      apply(JSON.parse(this.storage?.getItem(key) || '{}'));
    } catch {
      /* storage blocked or bad JSON */
    }
  }

  store(key, value) {
    try {
      this.storage?.setItem(key, JSON.stringify(value));
    } catch {
      /* storage blocked */
    }
  }

  async configureScpi() {
    const config = { enabled: $('scpiOn').checked, port: parseInt($('scpiPort').value, 10) || 5025, network: $('scpiNetwork').checked };
    this.store('scpi', config);
    try {
      this.scpi = await this.desktop.scpiConfigure(config);
    } catch (e) {
      this.scpi = { running: false };
      $('scpiOn').checked = false;
      this.toast(`${this.t('err')}: ${e.message}`, { error: true });
    }
    this.renderScpi();
  }

  renderScpi() {
    const s = this.scpi;
    const t = this.t;
    const host = s.running && s.network ? '<host>' : '127.0.0.1';
    const port = s.port || parseInt($('scpiPort').value, 10) || 5025;
    $('scpiInfo').replaceChildren(...[[t('apiUrl'), s.running ? `TCPIP::${s.network ? '0.0.0.0' : '127.0.0.1'}::${port}::SOCKET` : t('apiStopped')]]
      .flatMap(([k, v]) => [el('span', { class: 'k', textContent: k }), el('span', { class: 'v', textContent: v })]));
    setText($('scpiExamples'), [
      `printf '*IDN?\\nMEAS?\\n' | nc ${host} ${port}`,
      '',
      'import pyvisa',
      "rm = pyvisa.ResourceManager('@py')",
      `m = rm.open_resource('TCPIP::${host}::${port}::SOCKET',`,
      "                     read_termination='\\n', write_termination='\\n')",
      "print(m.query('*IDN?'))",
      "m.write('MEAS:MODE DCV')",
      "print(m.query('MEAS:ALL?'), m.query('SYST:ERR?'))",
      "csv = bytes(m.query_binary_values('WAVE?', datatype='B', container=bytearray))",
    ].join('\n'));
  }

  async configureMqtt() {
    const config = {
      enabled: $('mqttOn').checked,
      host: $('mqttHost').value.trim(),
      port: parseInt($('mqttPort').value, 10) || ($('mqttTls').checked ? 8883 : 1883),
      prefix: $('mqttPrefix').value.trim() || 'openscope',
      tls: $('mqttTls').checked,
      retain: $('mqttRetain').checked,
      username: $('mqttUser').value.trim(),
    };
    this.store('mqtt', config);
    try {
      this.mqtt = await this.desktop.mqttConfigure({ ...config, password: $('mqttPass').value });
    } catch (e) {
      this.mqtt = { state: 'off', error: e.message };
      $('mqttOn').checked = false;
      this.toast(`${this.t('err')}: ${e.message}`, { error: true });
    }
    this.renderMqtt();
  }

  renderMqtt() {
    const m = this.mqtt || {};
    const text = { off: '', connecting: this.t('mqttConnecting'), on: `${this.t('mqttOn')} · ${m.sent || 0}`, waiting: `${this.t('mqttRetry')}: ${m.error || ''}` }[m.state] ?? '';
    setText($('mqttState'), text);
    $('mqttState').classList.toggle('bad', m.state === 'waiting');
    for (const id of ['mqttHost', 'mqttPort', 'mqttPrefix', 'mqttTls', 'mqttUser', 'mqttPass', 'mqttRetain']) $(id).disabled = m.state !== 'off' && !!m.state;
  }

  show(visible) {
    this.visible = visible;
    if (visible) {
      this.render();
      this.deviceLog();
      clearInterval(this.timer);
      this.timer = setInterval(() => this.deviceLog(), 3000);
    } else {
      clearInterval(this.timer);
    }
  }

  setSystem(sys) {
    this.system = sys;
    if (this.visible) this.render();
  }

  render() {
    const s = this.session;
    const sys = this.system;
    const t = this.t;
    setText($('idn'), s.idn ? `${s.idn.hw} · ${s.idn.version}` : '');
    kv($('sysTable'), [
      [t('k_version'), s.idn?.version || '—'],
      [t('k_hw'), s.idn ? `${s.idn.model} ${s.idn.hw}` : '—'],
      [t('k_screen'), s.screen || '—'],
      [t('k_battery'), sys ? `${sys.batteryPct}% · ${(sys.batteryMv / 1000).toFixed(2)} V${sys.charging ? ' ⚡' : ''}` : '—'],
      [t('k_load'), sys ? `${sys.loadPct}% (peak ${sys.peakPct}%)` : '—'],
      [t('k_render'), sys ? `${sys.renderMs} ms` : '—'],
      [t('k_frame'), sys && sys.frameMs ? `${sys.frameMs} ms · ${(1000 / sys.frameMs).toFixed(1)} fps` : '—'],
    ]);
    $('bootBtn').disabled = s.state !== 'on';
    for (const id of ['devLogStart', 'devLogStop', 'devLogInt']) $(id).disabled = s.state !== 'on' || !s.caps.u8;
  }

  async deviceLog(action) {
    const s = this.session;
    if (s.state !== 'on') return;
    if (!s.caps.u8) {
      setText($('devLogState'), this.t('needU8'));
      return;
    }
    try {
      const st = await s.deviceLog(action, parseFloat($('devLogInt').value) || 1);
      setText($('devLogState'), st ? `${st.active ? this.t('logOn') : this.t('logOff')} · N=${st.samples} · LOG ${st.files}` : '');
    } catch (e) {
      if (action) this.toast(`${this.t('err')}: ${e.message}`, { error: true });
    }
  }

  async pickFirmware() {
    const info = await this.desktop.pickFirmware().catch((e) => {
      this.toast(`${this.t('err')}: ${e.message}`, { error: true });
      return null;
    });
    if (!info) return;
    this.firmware = info.ok ? info : null;
    const t = this.t;
    kv($('fwInfo'), info.ok ? [
      [t('k_file'), info.name],
      [t('k_version'), info.version || '?'],
      [t('k_size'), `${(info.size / 1024).toFixed(1)} KB`],
      [t('k_base'), `0x${info.base.toString(16).toUpperCase()}`],
      [t('k_target'), info.hw],
    ] : [[t('k_file'), info.name], [t('err'), info.error]]);
    $('fwFlashBtn').disabled = !info.ok;
    const connectedHw = this.session.idn?.hw;
    if (info.ok && connectedHw && (connectedHw === 'HW4.0') !== (info.hw === 'HW4.0')) {
      this.toast(t('fwWrongHw'), { error: true });
    }
  }

  async flash() {
    if (!this.firmware || !window.confirm(`${this.t('fwConfirm')}\n\n${this.firmware.name}`)) return;
    try {
      await this.onBeforeFlash();   // releases the serial port for the flasher
      await this.desktop.flashFirmware();
      this.toast(this.t('fwStarted'));
      this.firmware = null;
      $('fwFlashBtn').disabled = true;
    } catch (e) {
      this.toast(`${this.t('err')}: ${e.message}`, { error: true });
    }
  }

  async configureApi() {
    const config = { enabled: $('apiOn').checked, port: parseInt($('apiPort').value, 10) || 8765, allowControl: $('apiControl').checked };
    try {
      this.storage?.setItem('api', JSON.stringify(config));
    } catch {
      /* storage blocked */
    }
    try {
      this.api = await this.desktop.apiConfigure(config);
    } catch (e) {
      this.api = { running: false };
      $('apiOn').checked = false;
      this.toast(`${this.t('err')}: ${e.message}`, { error: true });
    }
    this.renderApi();
  }

  renderApi() {
    this.renderScpi();
    this.renderMqtt();
    const a = this.api;
    const t = this.t;
    kv($('apiInfo'), a.running
      ? [[t('apiUrl'), a.url], ...(a.allowControl ? [[t('apiToken'), a.token]] : [])]
      : [[t('apiUrl'), t('apiStopped')]]);
    const base = a.running ? a.url : 'http://127.0.0.1:8765';
    setText($('apiExamples'), [
      `curl ${base}/api/reading`,
      `curl ${base}/metrics          # Prometheus / Grafana`,
      `curl -N ${base}/api/events    # SSE stream`,
      ...(a.allowControl ? [`curl -X POST -H 'Authorization: Bearer ${a.token || '<token>'}' \\`,
        `     -H 'Content-Type: application/json' -d '{"command":"MEAS:MODE DCV"}' ${base}/api/command`] : []),
      '',
      '# Home Assistant (configuration.yaml)',
      'sensor:',
      '  - platform: rest',
      `    resource: ${base}/api/reading`,
      '    name: OpenScope',
      '    value_template: "{{ value_json.reading.v }}"',
      '    json_attributes_path: "$.reading"',
      '    json_attributes: [unit, mode, base]',
    ].join('\n'));
  }
}
