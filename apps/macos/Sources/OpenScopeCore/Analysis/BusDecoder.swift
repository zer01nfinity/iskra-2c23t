// Serial protocol decoders on captured waveforms (millivolts, one sample
// period): UART on one channel, I²C (SCL + SDA) and SPI (CLK + MOSI) on both.
// Each decoder returns frames with sample indices (`start`, `end`), so the
// scope can annotate them and export a table.
import Foundation

/// One decoded item: a byte, an address or a bus condition.
public struct DecodedFrame: Equatable, Sendable, Identifiable {
    public enum Kind: String, Sendable {
        case start, restart, stop, addr, data
    }

    public enum FrameError: String, Sendable {
        case framing, parity
    }

    public enum Direction: String, Sendable {
        case read = "R"
        case write = "W"
    }

    public var kind: Kind
    /// Byte value; the 7-bit address for `addr`; nil for start / stop.
    public var value: Int?
    /// First and last sample index.
    public var start: Int
    public var end: Int
    /// I²C acknowledge bit; nil where the bus has none.
    public var ack: Bool?
    /// I²C R/W bit of an address frame.
    public var rw: Direction?
    /// UART framing / parity error.
    public var error: FrameError?

    public var id: Int { start }

    public init(kind: Kind, value: Int? = nil, start: Int, end: Int, ack: Bool? = nil, rw: Direction? = nil,
                error: FrameError? = nil) {
        self.kind = kind
        self.value = value
        self.start = start
        self.end = end
        self.ack = ack
        self.rw = rw
        self.error = error
    }

    public func startSeconds(sampleNs: Double) -> Double { Double(start) * sampleNs / 1e9 }
    public func endSeconds(sampleNs: Double) -> Double { Double(end) * sampleNs / 1e9 }

    /// Short label for the scope annotation: "S", "Sr", "P", "@48W", "0x41 'A'", "0xA5!".
    public var label: String { BusDecoder.frameLabel(self) }
}

public struct UARTOptions: Equatable, Sendable {
    public enum Parity: String, Sendable { case none, even, odd }

    /// 0: detect the rate from the shortest pulses.
    public var baud: Int
    /// For an idle-low line.
    public var invert: Bool
    public var parity: Parity
    /// Already digitized levels (skips `digitize`).
    public var levels: [UInt8]?

    public init(baud: Int = 0, invert: Bool = false, parity: Parity = .none, levels: [UInt8]? = nil) {
        self.baud = baud
        self.invert = invert
        self.parity = parity
        self.levels = levels
    }
}

public struct UARTDecode: Equatable, Sendable {
    /// The rate used (given or detected); nil when none could be found.
    public var baud: Int?
    public var frames: [DecodedFrame]
}

public struct SPIOptions: Equatable, Sendable {
    public var cpol: Int
    public var cpha: Int
    public var lsbFirst: Bool
    /// Already digitized (clk, mosi) levels.
    public var levels: (clk: [UInt8], mosi: [UInt8])?

    public init(cpol: Int = 0, cpha: Int = 0, lsbFirst: Bool = false, levels: (clk: [UInt8], mosi: [UInt8])? = nil) {
        self.cpol = cpol
        self.cpha = cpha
        self.lsbFirst = lsbFirst
        self.levels = levels
    }

    /// SPI mode 0..3 (CPOL = bit 1, CPHA = bit 0).
    public init(mode: Int, lsbFirst: Bool = false) {
        self.init(cpol: (mode >> 1) & 1, cpha: mode & 1, lsbFirst: lsbFirst)
    }

    public static func == (a: SPIOptions, b: SPIOptions) -> Bool {
        a.cpol == b.cpol && a.cpha == b.cpha && a.lsbFirst == b.lsbFirst
            && a.levels?.clk == b.levels?.clk && a.levels?.mosi == b.levels?.mosi
    }
}

public struct SPIDecode: Equatable, Sendable {
    public var frames: [DecodedFrame]
    /// Median distance of the sampling edges, in samples.
    public var periodSamples: Int?
}

public struct LogicEdge: Equatable, Sendable {
    public var i: Int
    public var rise: Bool
}

public enum BusDecoder {
    public static let bauds = [300, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115_200, 230_400, 250_000,
                               460_800, 500_000, 921_600, 1_000_000]

    /// Logic levels with a threshold halfway between min and max and 10 %
    /// hysteresis. Nil when the channel carries no edges (flat line).
    public static func digitize(_ samples: [Double], threshold: Double? = nil, hysteresis: Double = 0.1,
                                minSwingMv: Double = 100) -> [UInt8]? {
        guard let lo = samples.min(), let hi = samples.max() else { return nil }
        let swing = hi - lo
        if threshold == nil && swing < minSwingMv { return nil }
        let mid = threshold ?? (lo + hi) / 2
        let h = swing * hysteresis / 2
        var out = [UInt8](repeating: 0, count: samples.count)
        var level: UInt8 = samples[0] >= mid ? 1 : 0
        for (i, v) in samples.enumerated() {
            if level == 1 && v < mid - h {
                level = 0
            } else if level == 0 && v > mid + h {
                level = 1
            }
            out[i] = level
        }
        return out
    }

    /// Indices where the level changes.
    public static func edges(_ levels: [UInt8]) -> [LogicEdge] {
        var out: [LogicEdge] = []
        for i in 1..<max(1, levels.count) where levels[i] != levels[i - 1] {
            out.append(LogicEdge(i: i, rise: levels[i] == 1))
        }
        return out
    }

    /// Bit time from the shortest pulse, snapped to a standard rate within 12 %.
    public static func autoBaud(_ levels: [UInt8], sampleNs: Double) -> Int? {
        let e = edges(levels)
        guard e.count >= 2 else { return nil }
        var runs: [Int] = []
        for k in 1..<e.count { runs.append(e[k].i - e[k - 1].i) }
        runs.sort()
        // the shortest few runs can be glitches: use the 10th percentile, at least 2 samples
        let shortest = runs[min(runs.count - 1, Int(Double(runs.count) * 0.1))]
        guard shortest >= 2 else { return nil }
        let baud = 1e9 / (Double(shortest) * sampleNs)
        guard baud.isFinite, baud > 0 else { return nil }
        var std = bauds[0]
        for b in bauds where abs(Double(b) - baud) < abs(Double(std) - baud) { std = b }
        return abs(Double(std) - baud) / Double(std) <= 0.12 ? std : Int(JSFormat.round(baud))
    }

    /// UART 8N1 (or 8E1 / 8O1 with `parity`), LSB first.
    public static func decodeUART(samples: [Double], sampleNs: Double, options: UARTOptions = UARTOptions()) -> UARTDecode {
        guard var lv = options.levels ?? digitize(samples) else {
            return UARTDecode(baud: options.baud > 0 ? options.baud : nil, frames: [])
        }
        if options.invert { lv = lv.map { $0 == 0 ? 1 : 0 } }
        guard let rate = options.baud > 0 ? options.baud : autoBaud(lv, sampleNs: sampleNs) else {
            return UARTDecode(baud: nil, frames: [])
        }
        let bit = 1e9 / (Double(rate) * sampleNs)   // samples per bit
        guard bit.isFinite, bit > 0 else { return UARTDecode(baud: rate, frames: []) }
        let nbits = options.parity == .none ? 8.0 : 9.0
        let at = { (x: Double) in Int(JSFormat.round(x)) }
        var frames: [DecodedFrame] = []
        let n = lv.count
        var i = 1
        while i < n {
            // falling edge out of idle (a high line)
            if !(lv[i - 1] == 1 && lv[i] == 0) {
                i += 1
                continue
            }
            let s = Double(i)
            let stopAtD = JSFormat.round(s + bit * (nbits + 1.5))
            if !(stopAtD < Double(n)) { break }
            let stopAt = Int(stopAtD)
            if lv[at(s + bit * 0.5)] != 0 {   // glitch, not a start bit
                i += 1
                continue
            }
            var value = 0
            var ones = 0
            for k in 0..<8 {
                let b = Int(lv[at(s + bit * (1.5 + Double(k)))])
                value |= b << k
                ones += b
            }
            var parityError = false
            if options.parity != .none {
                let p = Int(lv[at(s + bit * 9.5)])
                parityError = (ones + p) % 2 != (options.parity == .even ? 0 : 1)
            }
            let framingError = lv[stopAt] != 1
            frames.append(DecodedFrame(kind: .data, value: value, start: i,
                                       end: min(n - 1, at(s + bit * (nbits + 2))),
                                       error: framingError ? .framing : (parityError ? .parity : nil)))
            // resume in the stop bit; on a framing error, at the next edge
            i = framingError ? stopAt : stopAt + 1
        }
        return UARTDecode(baud: rate, frames: frames)
    }

    /// I²C: START / repeated START, address byte (7-bit + R/W), data bytes with
    /// ACK/NACK, STOP. Bits are sampled on SCL rising edges.
    public static func decodeI2C(scl: [Double], sda: [Double], levels: (scl: [UInt8], sda: [UInt8])? = nil) -> [DecodedFrame] {
        guard let c = levels?.scl ?? digitize(scl), let d = levels?.sda ?? digitize(sda) else { return [] }
        var frames: [DecodedFrame] = []
        var inFrame = false
        var bits: [UInt8] = []
        var byteStart = 0
        var first = true
        let n = min(c.count, d.count)
        for i in 1..<max(1, n) {
            if c[i] == 1 && c[i - 1] == 1 && d[i] != d[i - 1] {
                // SDA changes while SCL is high: START (falling) or STOP (rising)
                if d[i] == 0 {
                    frames.append(DecodedFrame(kind: inFrame ? .restart : .start, start: i, end: i))
                    inFrame = true
                    first = true
                } else if inFrame {
                    frames.append(DecodedFrame(kind: .stop, start: i, end: i))
                    inFrame = false
                }
                bits = []
                continue
            }
            if inFrame && c[i] == 1 && c[i - 1] == 0 {
                if bits.isEmpty { byteStart = i }
                bits.append(d[i])
                if bits.count == 9 {
                    var value = 0
                    for k in 0..<8 { value = (value << 1) | Int(bits[k]) }
                    let ack = bits[8] == 0
                    if first {
                        frames.append(DecodedFrame(kind: .addr, value: value >> 1, start: byteStart, end: i, ack: ack,
                                                   rw: value & 1 != 0 ? .read : .write))
                        first = false
                    } else {
                        frames.append(DecodedFrame(kind: .data, value: value, start: byteStart, end: i, ack: ack))
                    }
                    bits = []
                }
            }
        }
        return frames
    }

    /// SPI without chip select: CLK + MOSI, mode 0..3, 8 bits MSB first. A
    /// pause longer than four clock periods starts a new byte.
    public static func decodeSPI(clk: [Double], mosi: [Double], options: SPIOptions = SPIOptions()) -> SPIDecode {
        guard let c = options.levels?.clk ?? digitize(clk), let d = options.levels?.mosi ?? digitize(mosi) else {
            return SPIDecode(frames: [], periodSamples: nil)
        }
        let sampleRising = options.cpol == options.cpha
        let sampleEdges = edges(c).filter { $0.rise == sampleRising }.map(\.i)
        guard sampleEdges.count >= 8 else { return SPIDecode(frames: [], periodSamples: nil) }
        var gaps: [Int] = []
        for k in 1..<sampleEdges.count { gaps.append(sampleEdges[k] - sampleEdges[k - 1]) }
        let period = gaps.sorted()[gaps.count / 2]
        var frames: [DecodedFrame] = []
        var bits: [UInt8] = []
        var start = 0
        for (k, i) in sampleEdges.enumerated() {
            if !bits.isEmpty && i - sampleEdges[k - 1] > period * 4 { bits = [] }   // idle: framing restarts
            if bits.isEmpty { start = i }
            bits.append(i < d.count ? d[i] : 0)
            if bits.count == 8 {
                var value = 0
                for b in 0..<8 { value |= Int(bits[b]) << (options.lsbFirst ? b : 7 - b) }
                frames.append(DecodedFrame(kind: .data, value: value, start: start, end: i))
                bits = []
            }
        }
        return SPIDecode(frames: frames, periodSamples: period)
    }

    // MARK: text

    static func hex(_ v: Int) -> String { "0x" + String(format: "%02X", v) }

    static func printable(_ v: Int) -> String {
        guard v >= 0x20 && v < 0x7F, let u = Unicode.Scalar(v) else { return "" }
        return String(Character(u))
    }

    /// Short label for the scope annotation.
    public static func frameLabel(_ f: DecodedFrame) -> String {
        switch f.kind {
        case .start: return "S"
        case .restart: return "Sr"
        case .stop: return "P"
        case .addr:
            let v = f.value ?? 0
            return "@" + String(format: "%02X", v) + (f.rw?.rawValue ?? "") + (f.ack == false ? "!" : "")
        case .data:
            let v = f.value ?? 0
            let ch = printable(v)
            return hex(v) + (ch.isEmpty ? "" : " '\(ch)'") + (f.ack == false ? "!" : "") + (f.error != nil ? " ✗" : "")
        }
    }

    /// Text of all data bytes (UART / SPI), non-printables as \xNN.
    public static func framesText(_ frames: [DecodedFrame]) -> String {
        frames.filter { $0.kind == .data }.map { f -> String in
            let v = f.value ?? 0
            if v == 10 { return "\\n" }
            if v == 13 { return "\\r" }
            let p = printable(v)
            return p.isEmpty ? "\\x" + String(format: "%02x", v) : p
        }.joined()
    }

    /// The frame table: index,time_us,kind,value_hex,char,ack,rw,error
    public static func framesCsv(_ frames: [DecodedFrame], sampleNs: Double) -> String {
        var lines = ["index,time_us,kind,value_hex,char,ack,rw,error"]
        for (k, f) in frames.enumerated() {
            let time = JSFormat.fixed(Double(f.start) * sampleNs / 1000, 3)
            let value: String = f.value.map(hex) ?? ""
            let char: String = f.value.map { printable($0).filter { $0 != "\"" && $0 != "," } } ?? ""
            let ack: String = f.ack.map { $0 ? "ACK" : "NACK" } ?? ""
            let cells: [String] = [String(k), time, f.kind.rawValue, value, char, ack, f.rw?.rawValue ?? "", f.error?.rawValue ?? ""]
            lines.append(cells.joined(separator: ","))
        }
        return lines.joined(separator: "\n") + "\n"
    }

    // MARK: signal synthesis (tests and the demo device)

    /// Runs `count` times like the JS `for (k = 0; k < count; k++)` with a fractional count.
    private static func reps(_ count: Double) -> Int { count > 0 && count < 1e9 ? Int(count.rounded(.up)) : 0 }

    /// UART frames at `baud`, idle high, `hi` / `lo` millivolts; pads to `n` samples.
    public static func synthUART(_ bytes: [UInt8], baud: Double, sampleNs: Double, n: Int, hi: Double = 3300,
                                 lo: Double = 0, idleBits: Double = 2, gapBits: Double = 1) -> [Double] {
        let bit = 1e9 / (baud * sampleNs)
        var out = [Double](repeating: hi, count: max(0, n))
        guard bit.isFinite, bit > 0, idleBits.isFinite, gapBits.isFinite else { return out }
        var t = idleBits * bit
        for b in bytes {
            let bitsOf = [0] + (0..<8).map { (Int(b) >> $0) & 1 } + [1]
            for (k, v) in bitsOf.enumerated() {
                let a = Int(JSFormat.round(t + Double(k) * bit))
                let z = Int(JSFormat.round(t + Double(k + 1) * bit))
                var i = max(a, 0)
                while i < z && i < n {
                    out[i] = v != 0 ? hi : lo
                    i += 1
                }
            }
            t += (10 + gapBits) * bit
        }
        return out
    }

    /// I²C transaction: START, address + R/W, bytes, STOP; `bitSamples` per SCL period.
    /// `nack` lists the data byte indices answered with NACK.
    public static func synthI2C(addr: Int, rw: Int = 0, bytes: [UInt8] = [], nack: Set<Int> = [], bitSamples: Double = 20,
                                n: Int, hi: Double = 3300, lo: Double = 0, lead: Double = 20) -> (scl: [Double], sda: [Double]) {
        var scl: [Double] = []
        var sda: [Double] = []
        func push(_ c: Int, _ d: Int, _ count: Double) {
            for _ in 0..<reps(count) {
                scl.append(c != 0 ? hi : lo)
                sda.append(d != 0 ? hi : lo)
            }
        }
        let q = bitSamples / 4
        func sendBit(_ b: Int) {
            push(0, b, q)
            push(1, b, 2 * q)
            push(0, b, q)
        }
        func sendByte(_ v: Int, _ ackBit: Int) {
            for k in stride(from: 7, through: 0, by: -1) { sendBit((v >> k) & 1) }
            sendBit(ackBit)
        }
        push(1, 1, lead)
        push(1, 0, q)   // START: SDA falls while SCL is high
        push(0, 0, q)
        sendByte((addr << 1) | rw, 0)
        for (k, v) in bytes.enumerated() { sendByte(Int(v), nack.contains(k) ? 1 : 0) }
        push(0, 0, q)
        push(1, 0, q)
        push(1, 1, lead)   // STOP: SDA rises while SCL is high
        return (pad(scl, n, fill: hi), pad(sda, n, fill: hi))
    }

    /// SPI bytes, mode 0..3, MSB first, `gap` idle clock periods between bytes.
    public static func synthSPI(_ bytes: [UInt8], cpol: Int = 0, cpha: Int = 0, bitSamples: Double = 16, n: Int,
                                hi: Double = 3300, lo: Double = 0, lead: Double = 16, gap: Double = 0) -> (clk: [Double], mosi: [Double]) {
        var clk: [Double] = []
        var mosi: [Double] = []
        let idle = cpol != 0 ? hi : lo
        let active = cpol != 0 ? lo : hi
        func push(_ c: Double, _ d: Int, _ count: Double) {
            for _ in 0..<reps(count) {
                clk.append(c)
                mosi.append(d != 0 ? hi : lo)
            }
        }
        let h = bitSamples / 2
        push(idle, 0, lead)
        for (idx, v) in bytes.enumerated() {
            for k in stride(from: 7, through: 0, by: -1) {
                let b = (Int(v) >> k) & 1
                if cpha == 0 {
                    // data valid before the leading edge, sampled on it
                    push(idle, b, h)
                    push(active, b, h)
                } else {
                    // data changes on the leading edge, sampled on the trailing one
                    push(active, b, h)
                    push(idle, b, h)
                }
            }
            if gap != 0 && idx < bytes.count - 1 { push(idle, 0, gap * bitSamples) }
        }
        push(idle, 0, lead)
        return (pad(clk, n, fill: idle), pad(mosi, n, fill: lo))
    }

    private static func pad(_ a: [Double], _ n: Int, fill: Double) -> [Double] {
        var out = [Double](repeating: fill, count: max(0, n))
        for k in 0..<min(a.count, out.count) { out[k] = a[k] }
        return out
    }
}
