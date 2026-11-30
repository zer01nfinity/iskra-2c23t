// Screen images from the meter: SCREENSHOT:RLE? (firmware u8+) and
// SCREENSHOT? BMPs (16-bit RGB565 from the firmware, 24-bit from the demo).
use crate::error::{Error, Result};

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct RgbaImage {
    pub width: usize,
    pub height: usize,
    /// width * height * 4 bytes, RGBA, top row first.
    pub pixels: Vec<u8>,
}

#[inline]
fn put565(px: &mut [u8], i: usize, v: u16) {
    let (r, g, b) = ((v >> 11) & 0x1F, (v >> 5) & 0x3F, v & 0x1F);
    px[i] = ((r << 3) | (r >> 2)) as u8;
    px[i + 1] = ((g << 2) | (g >> 4)) as u8;
    px[i + 2] = ((b << 3) | (b >> 2)) as u8;
    px[i + 3] = 255;
}

/// "R565", u16 width, u16 height, PackBits over 16-bit pixels.
pub fn decode_rle565(b: &[u8]) -> Result<RgbaImage> {
    if b.len() < 8 || &b[0..4] != b"R565" {
        return Err(Error::NotR565);
    }
    let w = b[4] as usize | (b[5] as usize) << 8;
    let h = b[6] as usize | (b[7] as usize) << 8;
    let total = w * h;
    let mut px = vec![0u8; total * 4];
    let (mut p, mut n) = (8usize, 0usize);
    let word = |p: usize| b[p] as u16 | (b[p + 1] as u16) << 8;
    while p < b.len() && n < total {
        let head = b[p] as usize;
        p += 1;
        if head < 0x80 {
            if p + 2 > b.len() {
                break;
            }
            let v = word(p);
            p += 2;
            let mut k = 0;
            while k <= head && n < total {
                put565(&mut px, n * 4, v);
                k += 1;
                n += 1;
            }
        } else {
            let count = head - 0x7F;
            if p + 2 * count > b.len() {
                break;
            }
            let mut k = 0;
            while k < count && n < total {
                put565(&mut px, n * 4, word(p));
                k += 1;
                n += 1;
                p += 2;
            }
        }
    }
    if n != total || p != b.len() {
        return Err(Error::CorruptR565);
    }
    Ok(RgbaImage { width: w, height: h, pixels: px })
}

pub fn decode_bmp(b: &[u8]) -> Result<RgbaImage> {
    if b.len() < 54 || b[0] != 0x42 || b[1] != 0x4D {
        return Err(Error::NotBmp);
    }
    let u32_at = |o: usize| u32::from_le_bytes([b[o], b[o + 1], b[o + 2], b[o + 3]]);
    let offset = u32_at(10) as usize;
    let w = u32_at(18) as i32;
    let raw_h = u32_at(22) as i32;
    let h = raw_h.unsigned_abs() as usize;
    let bpp = u16::from_le_bytes([b[28], b[29]]);
    if bpp != 16 && bpp != 24 {
        return Err(Error::UnsupportedBmp(bpp));
    }
    if w <= 0 {
        return Err(Error::TruncatedBmp);
    }
    let w = w as usize;
    let row = ((w * bpp as usize / 8) + 3) & !3;
    if offset + row * h > b.len() {
        return Err(Error::TruncatedBmp);
    }
    let mut px = vec![0u8; w * h * 4];
    for y in 0..h {
        let src = offset + (if raw_h > 0 { h - 1 - y } else { y }) * row;
        for x in 0..w {
            let o = (y * w + x) * 4;
            if bpp == 16 {
                put565(&mut px, o, b[src + x * 2] as u16 | (b[src + x * 2 + 1] as u16) << 8);
            } else {
                let s = src + x * 3;
                px[o] = b[s + 2];
                px[o + 1] = b[s + 1];
                px[o + 2] = b[s];
                px[o + 3] = 255;
            }
        }
    }
    Ok(RgbaImage { width: w, height: h, pixels: px })
}

/// Encoder for the demo meter and tests (same format the firmware sends).
pub fn encode_rle565(width: usize, height: usize, px: &[u16]) -> Vec<u8> {
    let mut out = b"R565".to_vec();
    out.extend_from_slice(&[(width & 0xFF) as u8, (width >> 8) as u8, (height & 0xFF) as u8, (height >> 8) as u8]);
    let n = px.len();
    let mut i = 0;
    while i < n {
        let mut run = 1;
        while i + run < n && px[i + run] == px[i] && run < 128 {
            run += 1;
        }
        if run >= 2 {
            out.push((run - 1) as u8);
            out.extend_from_slice(&px[i].to_le_bytes());
            i += run;
            continue;
        }
        let mut lit = 1;
        while i + lit < n && lit < 128 && !(i + lit + 1 < n && px[i + lit] == px[i + lit + 1]) {
            lit += 1;
        }
        out.push((0x7F + lit) as u8);
        for k in 0..lit {
            out.extend_from_slice(&px[i + k].to_le_bytes());
        }
        i += lit;
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rle_round_trip_and_corruption() {
        let mut px: Vec<u16> = vec![0xF800; 300];
        px.extend((0..200u16).map(|i| i * 7));
        px.extend(vec![0x001F; 500]);
        let w = 50;
        let h = px.len() / 50;
        px.truncate(w * h);
        let data = encode_rle565(w, h, &px);
        let img = decode_rle565(&data).unwrap();
        assert_eq!((img.width, img.height), (w, h));
        assert_eq!(&img.pixels[0..4], &[255, 0, 0, 255]);
        assert!(decode_rle565(&data[..data.len() - 3]).is_err());
        let mut bad = b"BM".to_vec();
        bad.extend_from_slice(&data[2..]);
        assert!(decode_rle565(&bad).is_err());
        let bmp = decode_bmp(&crate::transport::demo::demo_bmp()).unwrap();
        assert_eq!((bmp.width, bmp.height), (320, 240));
    }
}
