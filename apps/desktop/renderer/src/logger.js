// Recording of samples and CSV export.

export class Recorder {
  constructor({ limit = 2_000_000 } = {}) {
    this.limit = limit;
    this.rows = [];
    this.start = 0;
    this.active = false;
    this.pendingNote = '';
    this.marks = 0;
  }

  toggle(now) {
    this.active = !this.active;
    if (this.active && !this.rows.length) this.start = now;
  }

  add(sample) {
    if (!this.active || !sample) return;
    if (this.rows.length >= this.limit) this.rows.shift();
    this.rows.push(this.pendingNote ? { ...sample, note: this.pendingNote } : sample);
    this.pendingNote = '';
  }

  // A marker: the text goes into the "note" column of the next sample.
  mark(text) {
    if (!this.active) return false;
    this.pendingNote = this.pendingNote ? `${this.pendingNote}; ${text}` : text;
    this.marks = (this.marks || 0) + 1;
    return true;
  }

  clear(now) {
    this.rows = [];
    this.start = now;
    this.pendingNote = '';
    this.marks = 0;
  }

  get count() {
    return this.rows.length;
  }

  durationS() {
    return this.rows.length ? Math.round((this.rows[this.rows.length - 1].t - this.start) / 1000) : 0;
  }
}

const field = (x) => {
  const s = String(x ?? '');
  return /[",\n\r]/.test(s) ? `"${s.replace(/"/g, '""')}"` : s;
};

// UTF-8 with a BOM so spreadsheet apps show "Ω", "µ" and "°C" correctly.
export function toCsv(rows, start) {
  const lines = ['time,elapsed_s,value,unit,value_si,unit_si,mode,relative,note'];
  for (const r of rows) {
    lines.push(
      [new Date(r.t).toISOString(), ((r.t - start) / 1000).toFixed(3), r.raw, r.unit, r.v.toPrecision(7), r.base, r.mode, r.rel ? 1 : 0, r.note || '']
        .map(field)
        .join(','),
    );
  }
  return `﻿${lines.join('\n')}\n`;
}

export const fileStamp = (d = new Date()) => d.toISOString().slice(0, 19).replace(/[:T]/g, '-');
