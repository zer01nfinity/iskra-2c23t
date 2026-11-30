<!-- The script editor: a monospaced textarea over a highlighted copy of the
     text (step words, numbers with units, strings, comments), with line
     numbers on the left; lines with parse errors are marked red. -->
<script setup lang="ts">
import { computed, ref } from "vue";

const props = defineProps<{ modelValue: string; errors: number[]; disabled?: boolean; current?: number | null }>();
const emit = defineEmits<{ "update:modelValue": [string]; blur: [] }>();

const area = ref<HTMLTextAreaElement>();
const back = ref<HTMLElement>();
const gutter = ref<HTMLElement>();

const lines = computed(() => props.modelValue.split("\n"));
const bad = computed(() => new Set(props.errors));

const esc = (s: string) => s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");

/** One line as HTML spans. */
function paint(line: string): string {
  const hash = line.indexOf("#");
  const code = hash >= 0 ? line.slice(0, hash) : line;
  const comment = hash >= 0 ? line.slice(hash) : "";
  let html = "";
  let first = true;
  for (const part of code.split(/("[^"]*"?|\s+)/)) {
    if (!part) continue;
    if (/^\s+$/.test(part)) html += part;
    else if (part.startsWith('"')) html += `<span class="s">${esc(part)}</span>`;
    else if (first) html += `<span class="k">${esc(part)}</span>`;
    else if (/^[±+-]?[\d.]/.test(part) || /^\d/.test(part)) html += `<span class="n">${esc(part)}</span>`;
    else if (/^[A-Z][A-Z0-9:_?]*$/.test(part)) html += `<span class="c">${esc(part)}</span>`;
    else html += esc(part);
    if (!/^\s+$/.test(part)) first = false;
  }
  if (comment) html += `<span class="m">${esc(comment)}</span>`;
  return html;
}
const painted = computed(() => lines.value.map(paint).join("\n") + "\n");

function sync() {
  if (!area.value) return;
  const { scrollTop, scrollLeft } = area.value;
  if (back.value) {
    back.value.scrollTop = scrollTop;
    back.value.scrollLeft = scrollLeft;
  }
  if (gutter.value) gutter.value.scrollTop = scrollTop;
}

/** Tab inserts two spaces instead of leaving the field. */
function key(e: KeyboardEvent) {
  if (e.key !== "Tab" || e.metaKey || e.ctrlKey) return;
  e.preventDefault();
  const el = e.target as HTMLTextAreaElement;
  const { selectionStart: a, selectionEnd: b, value } = el;
  emit("update:modelValue", value.slice(0, a) + "  " + value.slice(b));
  requestAnimationFrame(() => el.setSelectionRange(a + 2, a + 2));
}
</script>

<template>
  <div class="editor" :class="{ disabled }">
    <div ref="gutter" class="gutter mono" aria-hidden="true">
      <div
        v-for="(_, i) in lines"
        :key="i"
        class="ln"
        :class="{ bad: bad.has(i + 1), cur: current === i + 1 }"
      >
        {{ i + 1 }}
      </div>
    </div>
    <div class="body">
      <div ref="back" class="back mono" aria-hidden="true">
        <div class="layer">
          <div
            v-for="l in errors"
            :key="'e' + l"
            class="mark bad"
            :style="{ top: `calc(${l - 1} * var(--lh))` }"
          />
          <div v-if="current" class="mark cur" :style="{ top: `calc(${current - 1} * var(--lh))` }" />
          <pre><code v-html="painted" /></pre>
        </div>
      </div>
      <textarea
        ref="area"
        class="mono"
        spellcheck="false"
        autocapitalize="off"
        autocomplete="off"
        wrap="off"
        :value="modelValue"
        :readonly="disabled"
        @input="emit('update:modelValue', ($event.target as HTMLTextAreaElement).value)"
        @scroll="sync"
        @keydown="key"
        @blur="emit('blur')"
      />
    </div>
  </div>
</template>

<style scoped>
.editor {
  --lh: 20px;
  --pad: 10px;
  display: flex;
  min-height: 300px;
  flex: 1;
  background: rgba(255, 255, 255, 0.035);
  border: 1px solid rgba(255, 255, 255, 0.05);
  border-radius: 8px;
  overflow: hidden;
  transition: border-color 0.2s, box-shadow 0.2s;
}
.editor:focus-within {
  border-color: rgba(10, 132, 255, 0.7);
  box-shadow: 0 0 0 3px rgba(10, 132, 255, 0.2);
}
.mono {
  font-family: var(--mono);
  font-size: 13px;
  line-height: var(--lh);
  font-variant-ligatures: none;
  tab-size: 2;
}
.gutter {
  flex: none;
  width: 40px;
  padding: var(--pad) 8px var(--pad) 0;
  text-align: right;
  color: var(--text-3);
  overflow: hidden;
  border-right: 1px solid rgba(255, 255, 255, 0.04);
  font-size: 11.5px;
}
.ln {
  height: var(--lh);
  transition: color 0.2s;
}
.ln.bad {
  color: var(--red);
  font-weight: 700;
}
.ln.cur {
  color: var(--accent);
  font-weight: 700;
}
.body {
  position: relative;
  flex: 1;
  min-width: 0;
}
.back,
textarea {
  position: absolute;
  inset: 0;
  margin: 0;
  padding: var(--pad) 12px;
  white-space: pre;
  overflow: auto;
  border: 0;
  border-radius: 0;
  background: transparent;
}
.layer {
  position: relative;
  min-width: max-content;
}
.layer pre {
  margin: 0;
  font: inherit;
  position: relative;
}
.back {
  color: var(--text);
  pointer-events: none;
  scrollbar-width: none;
}
.back::-webkit-scrollbar {
  display: none;
}
textarea {
  resize: none;
  color: transparent;
  caret-color: var(--text);
  z-index: 1;
}
textarea:focus {
  box-shadow: none;
  border: 0;
}
textarea::selection {
  background: rgba(10, 132, 255, 0.35);
  color: transparent;
}
.disabled textarea {
  cursor: default;
}
.disabled .back {
  opacity: 0.75;
}
.back :deep(.k) {
  color: #ff9f6b;
}
.back :deep(.n) {
  color: var(--amber);
}
.back :deep(.c) {
  color: #8fd0ff;
}
.back :deep(.s) {
  color: #a6e3a1;
}
.back :deep(.m) {
  color: #7a7a7a;
}
.mark {
  position: absolute;
  left: -12px;
  right: -12px;
  height: var(--lh);
  pointer-events: none;
}
.mark.bad {
  background: rgba(255, 77, 77, 0.1);
  box-shadow: inset 2px 0 0 var(--red);
}
.mark.cur {
  background: color-mix(in srgb, var(--accent) 12%, transparent);
  box-shadow: inset 2px 0 0 var(--accent);
  transition: top 0.25s var(--ease);
}
</style>
