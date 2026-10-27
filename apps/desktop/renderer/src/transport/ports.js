// Picks the OpenScope serial port among those the browser can see.

export const OPENSCOPE_VID = 0x2e3c;
export const OPENSCOPE_PID = 0x5720;

export function isOpenScope(port) {
  const info = port && typeof port.getInfo === 'function' ? port.getInfo() : {};
  return info.usbVendorId === OPENSCOPE_VID && info.usbProductId === OPENSCOPE_PID;
}

export function pickPort(ports) {
  return (ports || []).find(isOpenScope) || null;
}
