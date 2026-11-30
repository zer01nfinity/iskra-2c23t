<!-- Virtual front panel: the meter's screen, live (about 8 frames a second on
     firmware u8+, else 1.25), and all its keys (a long press over 0.7 s sends
     the long-press event). The screen is mirrored only while this section is
     open. -->
<script setup lang="ts">
import { computed, onActivated, onDeactivated, onUnmounted, reactive, ref, watch } from "vue";
import { api, errorText } from "../api";
import { connected, flash, store } from "../store";
import { fill, t } from "../i18n";
import Panel from "../components/Panel.vue";
import Switch from "../components/Switch.vue";
import KeyButton from "./panel/KeyButton.vue";
import { LONG_KEYS, keyName } from "./panel/keys";

const canvas = ref<HTMLCanvasElement>();
const hasImage = ref(false);
const live = ref(true);
const fps = ref(0);
const lit = reactive<Record<string, boolean>>({});
let png = "";
let active = false;
let loop = 0;

async function show(b64: string) {
  const bin = atob(b64);
  const buf = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) buf[i] = bin.charCodeAt(i);
  const bmp = await createImageBitmap(new Blob([buf], { type: "image/png" }));
  const c = canvas.value;
  if (!c) return;
  if (c.width !== bmp.width || c.height !== bmp.height) {
    c.width = bmp.width;
    c.height = bmp.height;
  }
  const g = c.getContext("2d")!;
  g.imageSmoothingEnabled = false;
  g.drawImage(bmp, 0, 0);
  bmp.close();
  png = b64;
  hasImage.value = true;
}

const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

/** One mirror loop at a time: a new one ends the old (loop id). */
async function mirror() {
  const id = ++loop;
  let frames = 0;
  let since = performance.now();
  while (id === loop && active && live.value && connected()) {
    try {
      const r = await api.section("front_panel", { op: "screenshot" });
      if (id !== loop) break;
      await show(r.png);
      frames++;
    } catch {
      /* a missed frame; try again */
    }
    const dt = (performance.now() - since) / 1000;
    if (dt >= 1) {
      fps.value = frames / dt;
      frames = 0;
      since = performance.now();
    }
    await sleep(store.state?.caps.u8 ? 120 : 800);
  }
  if (id === loop) fps.value = 0;
}
const restart = () => {
  loop++;
  if (active && live.value && connected()) mirror();
};
watch([live, () => store.state?.state], restart);

async function press(name: string, long: boolean) {
  try {
    await api.section("front_panel", { op: "key", name, long });
  } catch (e) {
    flash(errorText(e), true);
  }
}

function keydown(e: KeyboardEvent) {
  if (e.metaKey || e.ctrlKey || e.altKey || !connected()) return;
  const el = e.target as HTMLElement | null;
  if (el && (el.isContentEditable || ["INPUT", "SELECT", "TEXTAREA"].includes(el.tagName))) return;
  const name = keyName(e);
  if (!name) return;
  e.preventDefault();
  if (e.repeat) return;
  lit[name] = true;
  setTimeout(() => (lit[name] = false), 160);
  press(name, e.shiftKey && LONG_KEYS.includes(name));
}

onActivated(() => {
  active = true;
  window.addEventListener("keydown", keydown);
  restart();
});
const stop = () => {
  active = false;
  loop++;
  window.removeEventListener("keydown", keydown);
};
onDeactivated(stop);
onUnmounted(stop);

async function savePng() {
  if (!png) return;
  const name = await api.saveBase64("openscope-screen.png", png, "png");
  if (name) flash(t("Збережено: ", "Saved: ") + name);
}

const placeholder = computed(() =>
  connected() ? t("Завантаження екрана…", "Loading the screen…") : t("Прилад не підключено", "No meter"),
);
const off = computed(() => !connected());
</script>

<template>
  <div class="fp">
    <div class="left">
      <div class="bezel">
        <canvas ref="canvas" class="screen" :class="{ shown: hasImage, stale: !live || off }" width="320" height="240" />
        <Transition name="fade">
          <div v-if="!hasImage" class="placeholder">{{ placeholder }}</div>
        </Transition>
      </div>
      <Panel class="under">
        <div class="fkeys">
          <KeyButton v-for="k in ['F1', 'F2', 'F3', 'F4']" :key="k" :name="k" :lit="lit[k]" :disabled="off" @press="press" />
        </div>
        <div class="row">
          <Switch v-model="live" :label="t('Наживо', 'Live')" />
          <span class="caption mono fps">{{ fill(t("%.1f кадр/с", "%.1f fps"), fps) }}</span>
          <div class="spacer" />
          <button class="btn" :disabled="!hasImage" @click="savePng">{{ t("Зберегти PNG", "Save PNG") }}</button>
        </div>
      </Panel>
    </div>
    <div class="right">
      <Panel :title="t('Кнопки', 'Keys')">
        <div class="pad">
          <div class="r3">
            <KeyButton v-for="k in ['MENU', 'AUTO', 'SAVE']" :key="k" :name="k" :lit="lit[k]" :disabled="off" @press="press" />
          </div>
          <div class="r2">
            <KeyButton v-for="k in ['CH1', 'CH2']" :key="k" :name="k" :lit="lit[k]" :disabled="off" @press="press" />
          </div>
          <div class="divider" />
          <div class="r3">
            <span />
            <KeyButton name="UP" label="▲" :lit="lit.UP" :disabled="off" @press="press" />
            <span />
            <KeyButton name="LEFT" label="◀" :lit="lit.LEFT" :disabled="off" @press="press" />
            <KeyButton name="OK" :lit="lit.OK" :disabled="off" @press="press" />
            <KeyButton name="RIGHT" label="▶" :lit="lit.RIGHT" :disabled="off" @press="press" />
            <span />
            <KeyButton name="DOWN" label="▼" :lit="lit.DOWN" :disabled="off" @press="press" />
            <span />
          </div>
        </div>
      </Panel>
      <Panel :title="t('Підказка', 'Hint')">
        <div class="hint">
          {{
            t(
              "Утримання кнопки довше 0.7 с — довге натискання (F1–F4, AUTO, SAVE, CH1). Клавіатура: стрілки, Enter = OK, Esc = MENU, 1–4 = F1–F4, A = AUTO, S = SAVE, C/V = CH1/CH2.",
              "Hold a key over 0.7 s for a long press (F1–F4, AUTO, SAVE, CH1). Keyboard: arrows, Enter = OK, Esc = MENU, 1–4 = F1–F4, A = AUTO, S = SAVE, C/V = CH1/CH2.",
            )
          }}
        </div>
      </Panel>
    </div>
  </div>
</template>

<style scoped>
.fp {
  display: flex;
  gap: 18px;
  align-items: flex-start;
}
.left {
  flex: 0 1 660px;
  min-width: 360px;
  display: flex;
  flex-direction: column;
  gap: 12px;
}
.right {
  width: 300px;
  flex: none;
  display: flex;
  flex-direction: column;
  gap: 14px;
}
.bezel {
  position: relative;
  aspect-ratio: 660 / 500;
  background: #000;
  border-radius: 14px;
  padding: 10px;
  display: flex;
  align-items: center;
  justify-content: center;
  box-shadow: 0 0 0 1px rgba(255, 255, 255, 0.05), 0 10px 30px -12px rgba(0, 0, 0, 0.8);
}
.screen {
  height: 100%;
  max-width: 100%;
  aspect-ratio: 4 / 3;
  image-rendering: pixelated;
  image-rendering: crisp-edges;
  opacity: 0;
  transform: scale(0.985);
  transition: opacity 0.4s var(--ease), transform 0.4s var(--ease), filter 0.4s;
}
.screen.shown {
  opacity: 1;
  transform: none;
}
.screen.shown.stale {
  filter: saturate(0.5) brightness(0.7);
}
.placeholder {
  position: absolute;
  inset: 0;
  display: flex;
  align-items: center;
  justify-content: center;
  color: var(--text-2);
  font-size: 15px;
}
.fkeys {
  display: grid;
  grid-template-columns: repeat(4, 1fr);
  gap: 8px;
}
.fps {
  min-width: 70px;
}
.pad {
  display: flex;
  flex-direction: column;
  gap: 8px;
}
.r3 {
  display: grid;
  grid-template-columns: repeat(3, 1fr);
  gap: 8px;
}
.r2 {
  display: grid;
  grid-template-columns: repeat(2, 1fr);
  gap: 8px;
  padding: 0 calc((100% - 16px) / 6 + 4px);
}
.divider {
  height: 1px;
  background: rgba(255, 255, 255, 0.08);
  margin: 2px 0;
}
.hint {
  font-size: 13px;
  color: var(--text-2);
  line-height: 1.4;
}
</style>
