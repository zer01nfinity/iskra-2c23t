// Test scripts: a few lines of text that drive the meter and check readings,
// e.g. a production test of a power supply board.
//
//   # 5 V rail
//   mode DCV
//   wait 1s
//   expect 4.9..5.1 V
//   expect 5 ±2% V within 3s
//   gen freq 1k
//   gen out on
//   key F1 long
//   send SCOPE:RUN
//   note "board 17"
//
// parseScript() is pure; runScript() talks to the meter through `ctx`.

import { parseSi } from './alarms.js';
import { WAVES, KEYS } from './protocol/commands.js';

const MODES = ['AUTO', 'DCV', 'ACV', 'RES', 'DIODE', 'CAP', 'LIVE', 'TEMP', 'AC10A', 'DC10A', 'ACMA', 'DCMA'];

// unit text -> [base unit, factor]
const UNITS = {
  V: ['V', 1], MV: ['V', 1e-3], UV: ['V', 1e-6],
  A: ['A', 1], MA: ['A', 1e-3], UA: ['A', 1e-6], 'µA': ['A', 1e-6],
  'Ω': ['Ω', 1], OHM: ['Ω', 1], R: ['Ω', 1], 'KΩ': ['Ω', 1e3], KOHM: ['Ω', 1e3], 'MΩ': ['Ω', 1e6], MOHM: ['Ω', 1e6],
  F: ['F', 1], MF: ['F', 1e-3], UF: ['F', 1e-6], 'µF': ['F', 1e-6], NF: ['F', 1e-9], PF: ['F', 1e-12],
  C: ['°C', 1], '°C': ['°C', 1],
};

function parseDuration(text) {
  const m = /^(\d+(?:\.\d+)?)(ms|s|m)?$/i.exec(text || '');
  if (!m) return null;
  const k = { ms: 1, s: 1000, m: 60000 }[(m[2] || 'ms').toLowerCase()];
  return parseFloat(m[1]) * k;
}

function unitOf(token) {
  if (!token) return null;
  const u = UNITS[token.toUpperCase()] || UNITS[token];
  return u ? { base: u[0], factor: u[1] } : undefined;
}

// "4.9..5.1", "5±2%", "5 ±0.1", "10k ±1%" (with the unit token after)
function parseExpect(args) {
  let rest = args.join(' ');
  let within = 3000;
  const w = /\s+within\s+(\S+)\s*$/i.exec(rest);
  if (w) {
    within = parseDuration(w[1]);
    if (within === null) return { error: `bad duration "${w[1]}"` };
    rest = rest.slice(0, w.index);
  }
  rest = rest.trim();
  if (/^"[^"]*"$|^[A-Z]+$/.test(rest) && !UNITS[rest.toUpperCase()]) {
    return { text: rest.replace(/"/g, ''), within };   // e.g. expect OPEN
  }
  const tokens = rest.split(/\s+/);
  let unit = null;
  if (tokens.length > 1) {
    unit = unitOf(tokens[tokens.length - 1]);
    if (unit === undefined) return { error: `unknown unit "${tokens[tokens.length - 1]}"` };
    tokens.pop();
  }
  const expr = tokens.join('');
  const factor = unit ? unit.factor : 1;
  let lo;
  let hi;
  let m;
  if ((m = /^(.+?)\.\.(.+)$/.exec(expr))) {
    lo = parseSi(m[1]);
    hi = parseSi(m[2]);
  } else if ((m = /^(.+?)±(.+?)(%?)$/.exec(expr)) || (m = /^(.+?)\+-(.+?)(%?)$/.exec(expr))) {
    const nom = parseSi(m[1]);
    const tol = parseSi(m[2]);
    if (nom === null || tol === null) return { error: `bad limits "${expr}"` };
    const d = m[3] ? (Math.abs(nom) * tol) / 100 : tol;
    lo = nom - d;
    hi = nom + d;
  } else {
    return { error: `expected "lo..hi" or "nominal ±tol[%]", got "${expr}"` };
  }
  if (lo === null || hi === null || lo > hi) return { error: `bad limits "${expr}"` };
  return { lo: lo * factor, hi: hi * factor, base: unit ? unit.base : null, within };
}

export function parseScript(text) {
  const steps = [];
  const errors = [];
  String(text || '').split(/\r?\n/).forEach((raw, idx) => {
    const line = idx + 1;
    const src = raw.replace(/\s+#.*$/, '').trim();
    if (!src || src.startsWith('#')) return;
    const [word, ...args] = src.split(/\s+/);
    const op = word.toLowerCase();
    const fail = (msg) => errors.push({ line, msg });
    const up = (s) => (s || '').toUpperCase();
    switch (op) {
      case 'mode':
        if (!MODES.includes(up(args[0]))) return fail(`unknown mode "${args[0] || ''}"`);
        return steps.push({ line, src, op, command: `MEAS:MODE ${up(args[0])}` });
      case 'screen':
        if (!['DMM', 'SCOPE', 'GEN', 'MENU', 'SETTINGS'].includes(up(args[0]))) return fail(`unknown screen "${args[0] || ''}"`);
        return steps.push({ line, src, op, command: `SCREEN ${up(args[0])}` });
      case 'gen': {
        const what = (args[0] || '').toLowerCase();
        const val = args[1];
        if (what === 'wave' && WAVES.includes(up(val))) return steps.push({ line, src, op, command: `GEN:WAVE ${up(val)}` });
        if (what === 'out' && /^(on|off)$/i.test(val || '')) return steps.push({ line, src, op, command: `GEN:OUT ${up(val)}` });
        if (['freq', 'duty', 'amp'].includes(what) && val) return steps.push({ line, src, op, command: `GEN:${up(what)} ${val}` });
        return fail('gen wave <name> | freq <hz> | duty <%> | amp <V> | out on|off');
      }
      case 'key':
        if (!KEYS.includes(up(args[0]))) return fail(`unknown key "${args[0] || ''}"`);
        return steps.push({ line, src, op, command: `KEY ${up(args[0])}${/^long$/i.test(args[1] || '') ? ' LONG' : ''}` });
      case 'send':
        if (!args.length) return fail('send <command>');
        return steps.push({ line, src, op, command: args.join(' ') });
      case 'wait': {
        const ms = parseDuration(args[0]);
        if (ms === null) return fail(`bad duration "${args[0] || ''}"`);
        return steps.push({ line, src, op, ms });
      }
      case 'expect': {
        const e = parseExpect(args);
        if (e.error) return fail(e.error);
        return steps.push({ line, src, op, ...e });
      }
      case 'note':
        return steps.push({ line, src, op, text: args.join(' ').replace(/^"|"$/g, '') });
      default:
        return fail(`unknown step "${word}"`);
    }
  });
  return { steps, errors };
}

const fmt = (v) => (Math.abs(v) >= 1e4 || (Math.abs(v) < 1e-3 && v !== 0) ? v.toExponential(4) : String(+v.toPrecision(6)));

// ctx: {send(cmd) -> reply (throws on ERR), nextReading(timeoutMs) -> reading
//       {value, v (base units or null), base} | null, sleep(ms), aborted() -> bool}
// onStep(result) is called after every step. Returns {passed, failed, results}.
export async function runScript(steps, ctx, onStep = () => {}) {
  const results = [];
  let failed = 0;
  let passed = 0;
  for (const step of steps) {
    if (ctx.aborted?.()) {
      results.push({ ...step, status: 'skipped', detail: 'aborted' });
      continue;
    }
    const r = { line: step.line, src: step.src, status: 'done', detail: '' };
    try {
      if (step.command) {
        r.detail = await ctx.send(step.command);
      } else if (step.op === 'wait') {
        await ctx.sleep(step.ms);
      } else if (step.op === 'note') {
        r.detail = step.text;
      } else if (step.op === 'expect') {
        const deadline = Date.now() + step.within;
        let last = null;
        let ok = false;
        while (!ok && Date.now() <= deadline && !ctx.aborted?.()) {
          last = await ctx.nextReading(Math.max(50, deadline - Date.now()));
          if (!last) break;
          if (step.text !== undefined) ok = last.value === step.text;
          else ok = last.v !== null && (!step.base || last.base === step.base) && last.v >= step.lo && last.v <= step.hi;
        }
        r.status = ok ? 'pass' : 'fail';
        const want = step.text !== undefined ? step.text : `${fmt(step.lo)}..${fmt(step.hi)} ${step.base || ''}`.trim();
        const got = last ? (last.v !== null && last.v !== undefined ? `${fmt(last.v)} ${last.base}` : last.value || '—') : 'no reading';
        r.detail = `${got} (${want})`;
        r.measured = last?.v ?? null;
      }
    } catch (e) {
      r.status = 'error';
      r.detail = e.message;
    }
    if (r.status === 'pass') passed += 1;
    if (r.status === 'fail' || r.status === 'error') failed += 1;
    results.push(r);
    onStep(r);
    if (r.status === 'error') break;   // the meter is in an unknown state
  }
  return { passed, failed, results };
}

export function reportCsv(results, meta = {}) {
  const q = (s) => `"${String(s ?? '').replace(/"/g, '""')}"`;
  const head = Object.entries(meta).map(([k, v]) => `# ${k}: ${v}`);
  const rows = results.map((r) => [r.line, q(r.src), r.status, q(r.detail)].join(','));
  return `﻿${[...head, 'line,step,status,detail', ...rows].join('\n')}\n`;
}
