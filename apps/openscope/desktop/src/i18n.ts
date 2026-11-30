// The app language. Strings live next to the code that uses them:
// t("Мультиметр", "Multimeter") gives Ukrainian and English inline; the other
// languages come from i18n/app.csv through i18n/strings.json
// (tools/i18n_gen.py), and a missing translation falls back to English.
import { ref } from "vue";
import strings from "./i18n/strings.json";

type Strings = { languages: { code: string; name: string; english: string }[]; table: Record<string, Record<string, string>> };
const data = strings as Strings;

export const languages = data.languages;
export const lang = ref("uk");

export function t(uk: string, en: string): string {
  const code = lang.value;
  if (code === "uk") return uk;
  if (code === "en") return en;
  return data.table[en]?.[code] ?? en;
}

/** printf-style placeholders of the shared strings ("%d", "%@", "%.1f"), filled in order. */
export function fill(template: string, ...args: (string | number)[]): string {
  let i = 0;
  return template.replace(/%(\.\d+)?([dfs@%])/g, (_, prec: string | undefined, kind: string) => {
    if (kind === "%") return "%";
    const a = args[i++];
    if (kind === "f" && typeof a === "number") return a.toFixed(prec ? Number(prec.slice(1)) : 6);
    return String(a ?? "");
  });
}

/** First start: the system language when we have it, else Ukrainian. */
export function systemLanguage(): string {
  const code = (navigator.language || "uk").slice(0, 2).toLowerCase();
  return languages.some((l) => l.code === code) ? code : "uk";
}

/** Texts of the meter's display keys (aux line, alerts). */
export function keyText(key: string): string {
  const k: Record<string, () => string> = {
    db: () => t("дБ", "dB"),
    d_short: () => t("коротке замикання", "short"),
    d_schottky: () => t("Шотткі / германій", "Schottky / germanium"),
    d_si: () => t("кремнієвий діод", "silicon diode"),
    d_double: () => t("два переходи", "two junctions"),
    d_led: () => t("світлодіод", "LED"),
    d_high: () => t("високий спад / обрив", "high drop / open"),
    d_open: () => t("розрив — діод не підключено", "open — no diode"),
    live_yes: () => t("ФАЗА! Небезпечна напруга", "LIVE! Dangerous voltage"),
    live_no: () => t("фази немає", "no live wire"),
    overload: () => t("перевантаження", "overload"),
    beyondRange: () => t("поза діапазоном", "beyond the range"),
    notDmm: () => t("Прилад не на екрані мультиметра — натисніть, щоб перейти", "The meter is not on its multimeter screen — click to switch"),
    hvDanger: () => t("НЕБЕЗПЕЧНА НАПРУГА", "DANGEROUS VOLTAGE"),
    hvWarn: () => t("Висока напруга ≥ 30 В", "High voltage ≥ 30 V"),
  };
  return k[key]?.() ?? key;
}
