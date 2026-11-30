// Two windows share this bundle: the main window and the tray widget (#widget).
import { createApp } from "vue";
import "./styles.css";
import App from "./App.vue";
import Widget from "./Widget.vue";
import { start, store, type Section } from "./store";
import { lang } from "./i18n";
import { sc, type Mode } from "./sections/scope/state";

const widget = location.hash === "#widget";
if (widget) document.body.classList.add("widget");
// macOS-style: no browser context menu, no text selection outside fields
window.addEventListener("contextmenu", (e) => {
  if (!(e.target instanceof HTMLInputElement || e.target instanceof HTMLTextAreaElement)) e.preventDefault();
});
// ?section=scope&scope=decoder&live=1&lang=en opens a view directly (documentation screenshots)
function applyQuery() {
  const q = new URLSearchParams(location.search);
  if (q.get("section")) store.section = q.get("section") as Section;
  if (q.get("lang")) lang.value = q.get("lang")!;
  if (q.get("scope")) sc.mode = q.get("scope") as Mode;
  if (q.get("live")) sc.live = true;
  if (q.get("shot")) document.body.classList.add("still"); // no animations mid-frame
}
start().then(() => {
  applyQuery();
  createApp(widget ? Widget : App).mount("#app");
});
