// The meter's keys (src/remote.c): those with a long press, the hold time,
// and the keyboard shortcuts of the front panel.
export const LONG_KEYS = ["F1", "F2", "F3", "F4", "AUTO", "SAVE", "CH1"];
export const LONG_MS = 700;

/** A keyboard key -> the meter key, or null. */
export function keyName(e: KeyboardEvent): string | null {
  const named: Record<string, string> = {
    ArrowUp: "UP", ArrowDown: "DOWN", ArrowLeft: "LEFT", ArrowRight: "RIGHT", Enter: "OK", Escape: "MENU",
  };
  if (named[e.key]) return named[e.key];
  const chars: Record<string, string> = {
    "1": "F1", "2": "F2", "3": "F3", "4": "F4", a: "AUTO", s: "SAVE", c: "CH1", v: "CH2",
  };
  // e.code keeps Shift+1 and other keyboard layouts working
  const code = /^(?:Digit|Key)(.)$/.exec(e.code)?.[1]?.toLowerCase();
  return chars[code ?? e.key.toLowerCase()] ?? null;
}
