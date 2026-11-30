// The app's state on the UI side: the meter (from backend events), the open
// section, short messages, the generator / logger / scope state.
import { reactive, watch } from "vue";
import { api, errorText, on, type DeviceState, type ReadingView, type StateView } from "./api";
import { lang, systemLanguage, t } from "./i18n";

export type Section = "dmm" | "scope" | "gen" | "panel" | "tests" | "system";

export const SECTIONS: { id: Section; screen?: string; accent: string }[] = [
  { id: "dmm", screen: "DMM", accent: "var(--amber)" },
  { id: "scope", screen: "SCOPE", accent: "var(--cyan)" },
  { id: "gen", screen: "GEN", accent: "var(--violet)" },
  { id: "panel", accent: "var(--orange)" },
  { id: "tests", accent: "var(--orange)" },
  { id: "system", accent: "var(--orange)" },
];

export function sectionTitle(s: Section): string {
  return {
    dmm: t("Мультиметр", "Multimeter"),
    scope: t("Осцилограф", "Oscilloscope"),
    gen: t("Генератор", "Generator"),
    panel: t("Панель", "Front panel"),
    tests: t("Тести", "Tests"),
    system: t("Система", "System"),
  }[s];
}

export interface Toast { id: number; text: string; error: boolean }

export const store = reactive({
  state: null as StateView | null,
  reading: null as ReadingView | null,
  section: "dmm" as Section,
  toasts: [] as Toast[],
  device: { gen: null, log: null, scopeRunning: null } as DeviceState,
  settings: {} as Record<string, any>,
  /** readings since start, for views that count them */
  readingSeq: 0,
});

export const connected = () => store.state?.state === "on";

let toastId = 0;
export function flash(text: string, error = false) {
  const id = ++toastId;
  store.toasts.push({ id, text, error });
  setTimeout(() => {
    const i = store.toasts.findIndex((x) => x.id === id);
    if (i >= 0) store.toasts.splice(i, 1);
  }, error ? 5000 : 3000);
}

/** Runs a command; errors become a message. Returns the reply or null. */
export async function run(command: string): Promise<string | null> {
  try {
    return await api.send(command);
  } catch (e) {
    flash(errorText(e), true);
    return null;
  }
}

export async function refreshDevice() {
  try {
    store.device = await api.deviceState();
  } catch {
    /* not connected */
  }
}

/** run() and then reload the generator / logger / scope state. */
export async function runRefresh(command: string) {
  await run(command);
  await refreshDevice();
}

export function setSection(s: Section) {
  if (s === store.section) return;
  store.section = s;
  const screen = SECTIONS.find((x) => x.id === s)?.screen;
  if (screen && connected() && store.state?.screen !== screen) run(`SCREEN ${screen}`);
}

export async function setLang(code: string) {
  lang.value = code;
  store.settings = await api.setSettings({ lang: code });
}

export async function start() {
  store.settings = await api.settings();
  lang.value = store.settings.lang || systemLanguage();
  store.state = await api.state();
  store.reading = await api.reading();
  await on<StateView>("state", (s) => (store.state = s));
  await on<ReadingView>("reading", (r) => {
    store.reading = r;
    store.readingSeq++;
  });
  await on("lost", () => flash(t("Прилад відключився", "The meter disconnected"), true));

  // when the meter's own screen changes (keys pressed on it), follow it; on
  // connect the meter follows the section open in the app
  let last = "";
  watch(
    () => store.state?.screen ?? "",
    (s) => {
      const first = last === "";
      last = s;
      const mine = SECTIONS.find((x) => x.id === store.section)?.screen;
      if (first && s && mine && mine !== s) {
        run(`SCREEN ${mine}`);
        last = mine;
      } else {
        const sec = SECTIONS.find((x) => x.screen === s);
        if (sec && sec.id !== store.section && mine) store.section = sec.id;
      }
    },
  );
  watch(
    () => [store.state?.state, store.state?.screen],
    () => refreshDevice(),
    { immediate: true },
  );
}
