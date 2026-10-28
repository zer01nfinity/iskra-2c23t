// Screen images from the meter: SCREENSHOT:RLE? (firmware u8+) and
// SCREENSHOT? BMPs (16-bit RGB565 from the firmware, 24-bit from the demo).
import Foundation

public struct RGBAImage: Equatable, Sendable {
    public var width: Int
    public var height: Int
    /// width * height * 4 bytes, RGBA, top row first.
    public var pixels: [UInt8]

    public init(width: Int, height: Int, pixels: [UInt8]) {
        self.width = width
        self.height = height
        self.pixels = pixels
    }
}

public enum ImageError: Error, Equatable, LocalizedError {
    case notR565, corrupt, notBMP, unsupportedBMP(Int), truncated

    public var errorDescription: String? {
        switch self {
        case .notR565: return "not an R565 image"
        case .corrupt: return "corrupt R565 image"
        case .notBMP: return "not a BMP image"
        case .unsupportedBMP(let b): return "unsupported BMP (\(b) bit)"
        case .truncated: return "truncated BMP"
        }
    }
}

public enum ScreenImage {
    @inline(__always) static func put565(_ px: inout [UInt8], _ i: Int, _ v: Int) {
        let r = (v >> 11) & 0x1F, g = (v >> 5) & 0x3F, b = v & 0x1F
        px[i] = UInt8((r << 3) | (r >> 2))
        px[i + 1] = UInt8((g << 2) | (g >> 4))
        px[i + 2] = UInt8((b << 3) | (b >> 2))
        px[i + 3] = 255
    }

    /// "R565", u16 width, u16 height, PackBits over 16-bit pixels.
    public static func decodeRLE565(_ data: Data) throws -> RGBAImage {
        let b = [UInt8](data)
        guard b.count >= 8, b[0] == 0x52, b[1] == 0x35, b[2] == 0x36, b[3] == 0x35 else { throw ImageError.notR565 }
        let w = Int(b[4]) | Int(b[5]) << 8
        let h = Int(b[6]) | Int(b[7]) << 8
        let total = w * h
        var px = [UInt8](repeating: 0, count: total * 4)
        var p = 8
        var n = 0
        while p < b.count && n < total {
            let head = Int(b[p])
            p += 1
            if head < 0x80 {
                guard p + 2 <= b.count else { break }
                let v = Int(b[p]) | Int(b[p + 1]) << 8
                p += 2
                var k = 0
                while k <= head && n < total {
                    put565(&px, n * 4, v)
                    k += 1
                    n += 1
                }
            } else {
                let count = head - 0x7F
                guard p + 2 * count <= b.count else { break }
                var k = 0
                while k < count && n < total {
                    put565(&px, n * 4, Int(b[p]) | Int(b[p + 1]) << 8)
                    k += 1
                    n += 1
                    p += 2
                }
            }
        }
        guard n == total, p == b.count else { throw ImageError.corrupt }
        return RGBAImage(width: w, height: h, pixels: px)
    }

    public static func decodeBMP(_ data: Data) throws -> RGBAImage {
        let b = [UInt8](data)
        guard b.count >= 54, b[0] == 0x42, b[1] == 0x4D else { throw ImageError.notBMP }
        func u32(_ o: Int) -> Int { Int(b[o]) | Int(b[o + 1]) << 8 | Int(b[o + 2]) << 16 | Int(b[o + 3]) << 24 }
        func i32(_ o: Int) -> Int { Int(Int32(bitPattern: UInt32(u32(o)))) }
        let offset = u32(10)
        let w = i32(18)
        let rawH = i32(22)
        let h = abs(rawH)
        let bpp = Int(b[28]) | Int(b[29]) << 8
        guard bpp == 16 || bpp == 24 else { throw ImageError.unsupportedBMP(bpp) }
        let row = ((w * bpp / 8) + 3) & ~3
        guard w > 0, offset + row * h <= b.count else { throw ImageError.truncated }
        var px = [UInt8](repeating: 0, count: w * h * 4)
        for y in 0..<h {
            let src = offset + (rawH > 0 ? h - 1 - y : y) * row
            for x in 0..<w {
                let o = (y * w + x) * 4
                if bpp == 16 {
                    put565(&px, o, Int(b[src + x * 2]) | Int(b[src + x * 2 + 1]) << 8)
                } else {
                    let s = src + x * 3
                    px[o] = b[s + 2]
                    px[o + 1] = b[s + 1]
                    px[o + 2] = b[s]
                    px[o + 3] = 255
                }
            }
        }
        return RGBAImage(width: w, height: h, pixels: px)
    }

    /// Encoder for the demo meter and tests (same format the firmware sends).
    public static func encodeRLE565(width: Int, height: Int, pixels565: [UInt16]) -> Data {
        var out: [UInt8] = Array("R565".utf8) + [UInt8(width & 0xFF), UInt8(width >> 8), UInt8(height & 0xFF), UInt8(height >> 8)]
        var i = 0
        let n = pixels565.count
        while i < n {
            var run = 1
            while i + run < n && pixels565[i + run] == pixels565[i] && run < 128 { run += 1 }
            if run >= 2 {
                out.append(UInt8(run - 1))
                out.append(UInt8(pixels565[i] & 0xFF))
                out.append(UInt8(pixels565[i] >> 8))
                i += run
                continue
            }
            var lit = 1
            while i + lit < n && lit < 128 && !(i + lit + 1 < n && pixels565[i + lit] == pixels565[i + lit + 1]) { lit += 1 }
            out.append(UInt8(0x7F + lit))
            for k in 0..<lit {
                out.append(UInt8(pixels565[i + k] & 0xFF))
                out.append(UInt8(pixels565[i + k] >> 8))
            }
            i += lit
        }
        return Data(out)
    }
}
