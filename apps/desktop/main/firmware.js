// Firmware images for the meter: sanity checks before flashing, and the
// macOS hand-over to scripts/flash_macos.py in Terminal (the raw write needs
// sudo, which the user approves there with Touch ID or the password).
const fs = require('fs');
const os = require('os');
const path = require('path');

const RAM_START = 0x20000000;
const RAM_END = 0x20036078;
const BASES = [
  { base: 0x08007000, hw: 'HW4.0' },
  { base: 0x08008000, hw: 'LT / older' },
];
const MAX_SIZE = 224 * 1024;

function inspectImage(buf) {
  if (!Buffer.isBuffer(buf) || buf.length < 1024) return { ok: false, error: 'file too small for a firmware image' };
  if (buf.length > MAX_SIZE) return { ok: false, error: `larger than ${MAX_SIZE / 1024} KB` };
  const sp = buf.readUInt32LE(0);
  const reset = buf.readUInt32LE(4);
  if (sp < RAM_START || sp > RAM_END || sp % 4) return { ok: false, error: 'no valid stack pointer: not an F2C23T app image' };
  if (!(reset & 1)) return { ok: false, error: 'reset vector is not Thumb code' };
  // The reset handler follows the vector table, so the highest base below it
  // is the one the image was linked for.
  const target = BASES.filter((b) => reset > b.base && reset < b.base + MAX_SIZE).sort((a, b) => b.base - a.base)[0];
  if (!target) return { ok: false, error: 'reset vector outside the application area' };
  const m = /v\d{4}\.\d+\.\d+(?:-u\d+)?/.exec(buf.toString('latin1'));
  return { ok: true, size: buf.length, sp, reset, base: target.base, hw: target.hw, version: m ? m[0] : '' };
}

const shellQuote = (s) => `'${String(s).replace(/'/g, "'\\''")}'`;

function flashScript(repoRoot, imagePath) {
  return [
    '#!/bin/zsh',
    `cd ${shellQuote(repoRoot)} || exit 1`,
    `python3 scripts/flash_macos.py --wait 600 ${shellQuote(imagePath)}`,
    'echo',
    'read -k1 "?Press any key to close…"',
    '',
  ].join('\n');
}

// Writes a .command file and opens it in Terminal. Returns its path.
function launchFlash({ repoRoot, imagePath, spawn }) {
  if (process.platform !== 'darwin') throw new Error('in-app flashing is implemented for macOS only');
  if (!fs.existsSync(path.join(repoRoot, 'scripts', 'flash_macos.py'))) throw new Error('scripts/flash_macos.py not found');
  const file = path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'openscope-')), 'flash.command');
  fs.writeFileSync(file, flashScript(repoRoot, imagePath), { mode: 0o700 });
  spawn('open', ['-a', 'Terminal', file], { detached: true, stdio: 'ignore' }).unref();
  return file;
}

module.exports = { inspectImage, flashScript, launchFlash, shellQuote };
