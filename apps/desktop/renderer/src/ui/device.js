// Device panel: identity, system status, screenshot preview.
import { $, setText } from './dom.js';

export function renderSystem(sys, t) {
  setText($('sys'), sys ? `${t('battery')} ${sys.batteryPct}%${sys.charging ? ' ⚡' : ''} · CPU ${sys.loadPct}%` : '');
}

// Shows a BMP; returns a function that renders it to PNG bytes.
export function showScreenshot(bmpBytes) {
  const img = $('shot');
  if (img.src) URL.revokeObjectURL(img.src);
  img.src = URL.createObjectURL(new Blob([bmpBytes], { type: 'image/bmp' }));
  img.hidden = false;
  return async () => {
    await img.decode();
    const c = document.createElement('canvas');
    c.width = img.naturalWidth;
    c.height = img.naturalHeight;
    c.getContext('2d').drawImage(img, 0, 0);
    const png = await new Promise((r) => c.toBlob(r, 'image/png'));
    return new Uint8Array(await png.arrayBuffer());
  };
}
