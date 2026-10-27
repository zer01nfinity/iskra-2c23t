// Tiny DOM helpers shared by the views.

export const $ = (id) => document.getElementById(id);

export function setText(el, text) {
  if (el.textContent !== text) el.textContent = text;
}

export function translateStatic(root, t) {
  root.querySelectorAll('[data-i18n]').forEach((el) => setText(el, t(el.dataset.i18n)));
}
