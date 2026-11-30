// Screenshots of the desktop app's UI for the docs: headless Chrome against
// the Vite dev server with the fake demo meter (apps/openscope/desktop:
// `npx vite`), waiting in real time so live views have data.
//   node tools/preview/app_shots.mjs [http://localhost:5173] [docs/img] [uk]
import { spawn } from "node:child_process";
import { writeFileSync, mkdtempSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const base = process.argv[2] ?? "http://localhost:5173";
const out = process.argv[3] ?? "docs/img";
const lang = process.argv[4] ?? "uk";
const suffix = lang === "uk" ? "" : `_${lang}`;
const chrome = process.env.CHROME ?? "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome";

const shots = [
  ["app_dmm", `?section=dmm&lang=${lang}`, 1260, 840, 9000],
  ["app_scope", `?section=scope&live=1&lang=${lang}`, 1260, 840, 4000],
  ["app_decoder", `?section=scope&scope=decoder&live=1&lang=${lang}`, 1260, 840, 4000],
  ["app_gen", `?section=gen&lang=${lang}`, 1260, 840, 2500],
  ["app_panel", `?section=panel&lang=${lang}`, 1260, 840, 4000],
  ["app_tests", `?section=tests&lang=${lang}`, 1260, 840, 2500],
  ["app_system", `?section=system&lang=${lang}`, 1260, 840, 2500],
  ["app_widget", `?lang=${lang}#widget`, 340, 470, 3000],
];

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const port = 9333;
const proc = spawn(chrome, [
  "--headless=new", "--disable-gpu", "--hide-scrollbars", `--remote-debugging-port=${port}`,
  `--user-data-dir=${mkdtempSync(join(tmpdir(), "shots-"))}`, "about:blank",
], { stdio: "ignore" });

let ws;
for (let i = 0; i < 50 && !ws; i++) {
  try {
    const pages = await (await fetch(`http://127.0.0.1:${port}/json`)).json();
    ws = new WebSocket(pages.find((p) => p.type === "page").webSocketDebuggerUrl);
  } catch { await sleep(200); }
}
await new Promise((r) => ws.addEventListener("open", r));
let id = 0;
const pending = new Map();
ws.addEventListener("message", (e) => {
  const m = JSON.parse(e.data);
  if (m.id && pending.has(m.id)) { pending.get(m.id)(m.result); pending.delete(m.id); }
});
const send = (method, params = {}) => new Promise((r) => { pending.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });

await send("Page.enable");
for (const [name, query, w, h, wait] of shots) {
  await send("Emulation.setDeviceMetricsOverride", { width: w, height: h, deviceScaleFactor: 2, mobile: false });
  const url = query.includes("#") ? query.replace("#", "&shot=1#") : `${query}&shot=1`;
  await send("Page.navigate", { url: `${base}/${url}` });
  await sleep(wait);
  const { data } = await send("Page.captureScreenshot", { format: "png" });
  writeFileSync(join(out, `${name}${suffix}.png`), Buffer.from(data, "base64"));
  console.log(`${name}${suffix}.png`);
}
ws.close();
proc.kill();
