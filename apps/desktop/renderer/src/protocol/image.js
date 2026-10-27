// Screen images from the meter -> {width, height, rgba} (Uint8ClampedArray,
// ready for ImageData). SCREENSHOT:RLE? (firmware u8+) and SCREENSHOT? BMPs
// (16-bit RGB565 with bit fields from the firmware, 24-bit from the demo).

const expand5 = (v) => (v << 3) | (v >> 2);
const expand6 = (v) => (v << 2) | (v >> 4);

function put565(rgba, i, v) {
  rgba[i] = expand5(v >> 11);
  rgba[i + 1] = expand6((v >> 5) & 0x3f);
  rgba[i + 2] = expand5(v & 0x1f);
  rgba[i + 3] = 255;
}

// "R565", u16 width, u16 height, PackBits over 16-bit pixels (docs/REMOTE.md).
export function decodeRle565(bytes) {
  if (bytes.length < 8 || String.fromCharCode(...bytes.subarray(0, 4)) !== 'R565') throw new Error('not an R565 image');
  const width = bytes[4] | (bytes[5] << 8);
  const height = bytes[6] | (bytes[7] << 8);
  const total = width * height;
  const rgba = new Uint8ClampedArray(total * 4);
  let p = 8;
  let px = 0;
  while (p < bytes.length && px < total) {
    const h = bytes[p++];
    if (h < 0x80) {
      if (p + 2 > bytes.length) break;
      const v = bytes[p] | (bytes[p + 1] << 8);
      p += 2;
      for (let n = 0; n <= h && px < total; n++, px++) put565(rgba, px * 4, v);
    } else {
      const n = h - 0x7f;
      if (p + 2 * n > bytes.length) break;
      for (let k = 0; k < n && px < total; k++, px++, p += 2) put565(rgba, px * 4, bytes[p] | (bytes[p + 1] << 8));
    }
  }
  if (px !== total || p !== bytes.length) throw new Error('corrupt R565 image');
  return { width, height, rgba };
}

export function decodeBmp(bytes) {
  if (bytes.length < 54 || bytes[0] !== 0x42 || bytes[1] !== 0x4d) throw new Error('not a BMP image');
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const offset = dv.getUint32(10, true);
  const width = dv.getInt32(18, true);
  const rawH = dv.getInt32(22, true);
  const height = Math.abs(rawH);
  const bpp = dv.getUint16(28, true);
  if (bpp !== 16 && bpp !== 24) throw new Error(`unsupported BMP (${bpp} bit)`);
  const row = (((width * bpp) / 8 + 3) & ~3);
  if (offset + row * height > bytes.length) throw new Error('truncated BMP');
  const rgba = new Uint8ClampedArray(width * height * 4);
  for (let y = 0; y < height; y++) {
    const src = offset + (rawH > 0 ? height - 1 - y : y) * row;
    for (let x = 0; x < width; x++) {
      const o = (y * width + x) * 4;
      if (bpp === 16) {
        put565(rgba, o, dv.getUint16(src + x * 2, true));
      } else {
        const s = src + x * 3;
        rgba[o] = bytes[s + 2];
        rgba[o + 1] = bytes[s + 1];
        rgba[o + 2] = bytes[s];
        rgba[o + 3] = 255;
      }
    }
  }
  return { width, height, rgba };
}

// Encoder (the firmware's algorithm), for the demo device and tests.
export function encodeRle565(width, height, pixels) {
  const out = [0x52, 0x35, 0x36, 0x35, width & 0xff, width >> 8, height & 0xff, height >> 8];
  const total = width * height;
  let p = 0;
  while (p < total) {
    const max = Math.min(128, total - p);
    let n = 1;
    while (n < max && pixels[p + n] === pixels[p]) n++;
    if (n >= 2) {
      out.push(n - 1, pixels[p] & 0xff, pixels[p] >> 8);
    } else {
      while (n < max && !(p + n + 1 < total && pixels[p + n] === pixels[p + n + 1])) n++;
      out.push(0x7f + n);
      for (let i = 0; i < n; i++) out.push(pixels[p + i] & 0xff, pixels[p + i] >> 8);
    }
    p += n;
  }
  return Uint8Array.from(out);
}
