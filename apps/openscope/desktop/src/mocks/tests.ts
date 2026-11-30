// Fake tests backend for UI work in a browser (see ../mock.ts): a rough
// parser with line numbers and a run that sends "test-step" / "test-done"
// events with made-up readings.
import { emit } from "../mock";

interface Step { line: number; src: string; status: string; detail: string; measured: number | null }

const KNOWN = ["mode", "screen", "wait", "expect", "gen", "key", "send", "note"];
let script = `# Приклад: шина 5 В і підтяжка 10 кОм
note "плата на перевірці"
mode DCV
wait 1s
expect 4.9..5.1 V within 3s

mode RES
expect 10k ±5% Ω within 4s

# сигнальний тракт: генератор на CH1
gen wave SINE
gen freq 1k
gen amp 1.0
gen out on
wait 300ms
gen out off`;
let runId = 0;
let results: Step[] = [];
let summary: { passed: number; failed: number; aborted: boolean } | null = null;
let timer = 0;

function lines(text: string) {
  return text
    .split("\n")
    .map((raw, i) => ({ line: i + 1, src: raw.replace(/#.*$/, "").trim() }))
    .filter((l) => l.src);
}

function parse(text: string) {
  const errors: { line: number; msg: string }[] = [];
  let steps = 0;
  for (const l of lines(text)) {
    const word = l.src.split(/\s+/)[0];
    if (!KNOWN.includes(word)) errors.push({ line: l.line, msg: `unknown step "${word}"` });
    else if (word === "wait" && !/^wait\s+\d+(\.\d+)?(ms|s)$/.test(l.src)) errors.push({ line: l.line, msg: `bad duration "${l.src.slice(5)}"` });
    else steps++;
  }
  return { errors, steps };
}

function result(l: { line: number; src: string }): { step: Step; delay: number } {
  const word = l.src.split(/\s+/)[0];
  const step: Step = { line: l.line, src: l.src, status: "done", detail: "", measured: null };
  let delay = 220;
  if (word === "note") step.detail = l.src.replace(/^note\s+"?|"$/g, "");
  else if (word === "wait") delay = Math.min(1200, parseFloat(l.src.slice(5)) * (l.src.endsWith("ms") ? 1 : 1000));
  else if (word === "expect") {
    delay = 700;
    const m = l.src.match(/expect\s+([\d.]+)\.\.([\d.]+)\s*(\S+)/);
    if (m) {
      const v = (Number(m[1]) + Number(m[2])) / 2 + 0.012;
      step.measured = v;
      step.status = "pass";
      step.detail = `${v.toFixed(4)} ${m[3]} (${m[1]}..${m[2]} ${m[3]})`;
    } else if (/OPEN/.test(l.src)) {
      step.status = "fail";
      step.detail = "9.982k Ω (OPEN)";
    } else {
      step.measured = 10012;
      step.status = "pass";
      step.detail = "10.01k Ω (9.5k..10.5k Ω)";
    }
  } else step.detail = "OK";
  return { step, delay };
}

function finish(aborted: boolean) {
  clearTimeout(timer);
  timer = 0;
  const passed = results.filter((r) => r.status === "pass").length;
  const failed = results.filter((r) => r.status === "fail" || r.status === "error").length;
  summary = { passed, failed, aborted };
  emit("test-done", { runId, passed, failed, aborted, results: aborted ? undefined : results });
}

function status() {
  return { runId, running: !!timer, results, summary, script };
}

export default async function (req: Record<string, any>): Promise<any> {
  switch (req.op) {
    case "status": return status();
    case "parse": return parse(req.script);
    case "save": script = req.script; return status();
    case "run": {
      script = req.script;
      const p = parse(script);
      if (p.errors.length) throw `${p.errors[0].line}: ${p.errors[0].msg}`;
      runId++;
      results = [];
      summary = null;
      const todo = lines(script);
      const next = () => {
        const l = todo.shift();
        if (!l) return finish(false);
        const { step, delay } = result(l);
        timer = window.setTimeout(() => {
          results.push(step);
          emit("test-step", { runId, index: results.length - 1, step });
          next();
        }, delay);
      };
      next();
      return status();
    }
    case "stop": if (timer) finish(true); return status();
    case "report": {
      const q = (s: string) => `"${s.replace(/"/g, '""')}"`;
      const rows = results.map((r) => `${r.line},${q(r.src)},${r.status},${q(r.detail)}`);
      return { csv: ["# device: demo", "line,step,status,detail", ...rows].join("\n") + "\n", name: "test-report.csv" };
    }
    default: throw `mock tests: ${req.op}`;
  }
}
