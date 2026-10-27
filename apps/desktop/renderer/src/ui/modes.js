// The function grid (multimeter modes).
import { $ } from './dom.js';

export const MODES = [
  ['AUTO', 'AUTO'], ['DCV', 'V⎓'], ['ACV', 'V∿'], ['RES', 'Ω'],
  ['DIODE', '▶|'], ['CAP', '⊣⊢'], ['LIVE', 'L'], ['TEMP', '°C'],
  ['DCMA', 'mA⎓'], ['ACMA', 'mA∿'], ['DC10A', '10A⎓'], ['AC10A', '10A∿'],
];

export function buildModeGrid(t, onSelect) {
  const grid = $('modeGrid');
  grid.replaceChildren();
  for (const [mode, symbol] of MODES) {
    const b = document.createElement('button');
    b.dataset.mode = mode;
    const big = document.createElement('span');
    big.textContent = symbol;
    const small = document.createElement('small');
    small.textContent = t(`m_${mode}`);
    b.append(big, small);
    b.addEventListener('click', () => onSelect(mode));
    grid.appendChild(b);
  }
}

export function highlightMode(mode) {
  const current = mode === 'CONT' ? 'DIODE' : mode;
  document.querySelectorAll('#modeGrid button').forEach((b) => b.classList.toggle('on', b.dataset.mode === current));
}
