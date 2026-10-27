// Byte framing of the OpenScope remote protocol (docs/REMOTE.md):
// text replies end with "\n"; binary replies are "#<n><len><bytes>\n".

const LF = 0x0a;
const HASH = 0x23;
const decoder = new TextDecoder();

export class ProtocolError extends Error {}

// Growable byte queue: appends without copying everything on each chunk.
export class FrameDecoder {
  constructor() {
    this.buf = new Uint8Array(4096);
    this.start = 0;
    this.end = 0;
  }

  get length() {
    return this.end - this.start;
  }

  push(bytes) {
    if (this.end + bytes.length > this.buf.length) {
      const live = this.length;
      if (live + bytes.length > this.buf.length / 2) {
        let size = this.buf.length;
        while (size < (live + bytes.length) * 2) size *= 2;
        const next = new Uint8Array(size);
        next.set(this.buf.subarray(this.start, this.end));
        this.buf = next;
      } else {
        this.buf.copyWithin(0, this.start, this.end);
      }
      this.start = 0;
      this.end = live;
    }
    this.buf.set(bytes, this.end);
    this.end += bytes.length;
  }

  clear() {
    this.start = 0;
    this.end = 0;
  }

  view() {
    return this.buf.subarray(this.start, this.end);
  }

  // Next "\n"-terminated line without the terminator (and a trailing "\r"),
  // or undefined if none is complete yet.
  takeLine() {
    const v = this.view();
    const nl = v.indexOf(LF);
    if (nl < 0) return undefined;
    let text = decoder.decode(v.subarray(0, nl));
    if (text.endsWith('\r')) text = text.slice(0, -1);
    this.start += nl + 1;
    return text;
  }

  // Next binary block (Uint8Array), undefined if incomplete. A text line in
  // its place (the firmware sends "ERR ..." when it cannot produce the block)
  // comes back as a ProtocolError value, as does a malformed header.
  takeBlock() {
    const v = this.view();
    if (!v.length) return undefined;
    if (v[0] !== HASH) {
      const line = this.takeLine();
      return line === undefined ? undefined : new ProtocolError(line);
    }
    if (v.length < 2) return undefined;
    const n = v[1] - 0x30;
    if (n < 1 || n > 9) return this.malformed();
    if (v.length < 2 + n) return undefined;
    let len = 0;
    for (let i = 0; i < n; i++) {
      const d = v[2 + i] - 0x30;
      if (d < 0 || d > 9) return this.malformed();
      len = len * 10 + d;
    }
    const end = 2 + n + len;
    if (v.length < end + 1) return undefined;
    const data = v.slice(2 + n, end);
    this.start += end + (v[end] === LF ? 1 : 0);
    return data;
  }

  malformed() {
    this.clear();
    return new ProtocolError('malformed block header');
  }
}
