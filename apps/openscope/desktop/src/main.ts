// Two windows share this bundle: the main window and the tray widget (#widget).
import { createApp } from "vue";
import "./styles.css";
import App from "./App.vue";
import Widget from "./Widget.vue";
import { start } from "./store";

const widget = location.hash === "#widget";
if (widget) document.body.classList.add("widget");
// macOS-style: no browser context menu, no text selection outside fields
window.addEventListener("contextmenu", (e) => {
  if (!(e.target instanceof HTMLInputElement || e.target instanceof HTMLTextAreaElement)) e.preventDefault();
});
start().then(() => createApp(widget ? Widget : App).mount("#app"));
