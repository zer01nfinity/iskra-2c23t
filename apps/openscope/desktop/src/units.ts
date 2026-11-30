// SI formatting like the meter app: 0.004712 V -> "4.712 mV".
const PREFIXES: [number, string][] = [
  [1e9, "G"], [1e6, "M"], [1e3, "k"], [1, ""], [1e-3, "m"], [1e-6, "µ"], [1e-9, "n"], [1e-12, "p"],
];

function precision(v: number, digits: number): string {
  if (v === 0) return (0).toFixed(Math.max(0, digits - 1));
  const mag = Math.floor(Math.log10(Math.abs(v)));
  return v.toFixed(Math.max(0, digits - 1 - mag));
}

export function si(v: number | null | undefined, base: string, digits = 4, fixed = false): string {
  if (v == null || !isFinite(v)) return "—";
  if (base === "°C" || base === "") return `${v.toFixed(Math.max(0, digits - 3))} ${base}`.trim();
  const a = Math.abs(v);
  const [f, p] = a === 0 ? [1, ""] : PREFIXES.find(([f]) => a >= f * 0.99995) ?? PREFIXES[PREFIXES.length - 1];
  let text = precision(v / f, digits);
  if (!fixed) text = String(Number(text));
  if (text === "-0") text = "0";
  return `${text} ${p}${base}`;
}

export const hz = (v: number) => si(v, "Hz", 6);

/** Firmware unit tokens -> display text. */
export function unitText(token: string): string {
  const t: Record<string, string> = {
    V: "V", MV: "mV", A: "A", MA: "mA", UA: "µA", OHM: "Ω", KOHM: "kΩ", MOHM: "MΩ",
    F: "F", MF: "mF", UF: "µF", NF: "nF", DEG: "°C",
  };
  return t[token.toUpperCase()] ?? token;
}
