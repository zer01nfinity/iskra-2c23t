// Reference waveforms (REF A / REF B): copies of a capture drawn dimmed
// under the live trace, exportable as JSON.

export const REF_SLOTS = ['A', 'B'];

export class RefStore {
  constructor() {
    this.slots = { A: null, B: null };
    this.visible = true;
  }

  save(slot, wave, label = '') {
    if (!REF_SLOTS.includes(slot) || !wave) return false;
    this.slots[slot] = {
      ch1: Float64Array.from(wave.ch1),
      ch2: Float64Array.from(wave.ch2),
      sampleNs: wave.sampleNs,
      vdivMv: [...(wave.vdivMv || [0, 0])],
      label: label || new Date().toISOString().slice(11, 19),
    };
    return true;
  }

  clear(slot) {
    if (slot) this.slots[slot] = null;
    else this.slots = { A: null, B: null };
  }

  get any() {
    return REF_SLOTS.some((s) => this.slots[s]);
  }

  toJSON() {
    const out = { format: 'openscope-ref', version: 1, refs: {} };
    for (const s of REF_SLOTS) {
      const r = this.slots[s];
      if (r) out.refs[s] = { ...r, ch1: [...r.ch1], ch2: [...r.ch2] };
    }
    return out;
  }

  // Loads refs from exported JSON (text or object); returns the slots loaded.
  load(json) {
    const data = typeof json === 'string' ? JSON.parse(json) : json;
    if (!data || data.format !== 'openscope-ref' || typeof data.refs !== 'object') throw new Error('not an OpenScope reference file');
    const loaded = [];
    for (const s of REF_SLOTS) {
      const r = data.refs[s];
      if (!r) continue;
      const ok = Array.isArray(r.ch1) && Array.isArray(r.ch2) && r.ch1.length > 1 && r.ch1.length <= 65536
        && r.ch1.length === r.ch2.length && Number.isFinite(r.sampleNs) && r.sampleNs > 0
        && r.ch1.every(Number.isFinite) && r.ch2.every(Number.isFinite);
      if (!ok) throw new Error(`bad reference ${s}`);
      this.slots[s] = {
        ch1: Float64Array.from(r.ch1),
        ch2: Float64Array.from(r.ch2),
        sampleNs: r.sampleNs,
        vdivMv: Array.isArray(r.vdivMv) ? r.vdivMv.slice(0, 2).map(Number) : [0, 0],
        label: String(r.label || s).slice(0, 40),
      };
      loaded.push(s);
    }
    return loaded;
  }
}
