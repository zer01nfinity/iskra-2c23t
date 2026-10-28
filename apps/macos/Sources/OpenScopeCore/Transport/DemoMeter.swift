// A simulated meter behind a byte transport, for the demo mode, screenshots
// of the UI and tests. It speaks the same byte protocol as the firmware, so
// the real Link, framing and parsers are exercised end to end.
import Foundation

public final class DemoFirmware: @unchecked Sendable {
    public static let signals = ["WAVE", "VI", "POWER", "UART", "I2C", "SPI"]
    static let modes = ["AUTO", "DCV", "ACV", "RES", "DIODE", "CAP", "LIVE", "TEMP", "AC10A", "DC10A", "ACMA", "DCMA"]
    static let screens = ["DMM", "SCOPE", "GEN", "MENU", "SETTINGS"]
    static let keys: Set<String> = ["OK", "UP", "DOWN", "LEFT", "RIGHT", "F1", "F2", "F3", "F4", "AUTO", "SAVE", "CH1", "CH2"]

    struct Value {
        var v: Double
        var unit: String
        var decimals: Int
    }

    private let now: () -> Date
    private let t0: Date
    public var screen = "DMM"
    public var mode = "DCV"
    var flags: [String: Bool] = ["HOLD": false, "REL": false, "LOCK": false]
    var held: Value?
    var ref = 0.0
    var gen = (wave: "SINE", freq: 1000.0, duty: 50, amp: 3.3, out: true)
    public var streamOn = false
    var scopeRun = true
    var log = (active: false, interval: 1, started: Date(), files: 0)
    public var signal = "WAVE"
    var arbSamples: [UInt8]?
    var arbSource = "NONE"
    var arbPending: [UInt8]?
    var arbExpected = 0
    var arbSaved = 0
    var tol = "OFF"
    var stats = (n: 0, sum: 0.0, min: Double.infinity, max: -Double.infinity)

    public init(now: @escaping () -> Date = Date.init) {
        self.now = now
        t0 = now()
    }

    var seconds: Double { now().timeIntervalSince(t0) }

    func resetStats() { stats = (0, 0, .infinity, -.infinity) }

    func reading() -> Value {
        let s = seconds
        switch mode {
        case "AUTO": return Value(v: 12.0 + 0.02 * sin(s), unit: "V", decimals: 3)
        case "ACV": return Value(v: 229.4 + 1.8 * sin(s / 5), unit: "V", decimals: 1)
        case "RES": return Value(v: 4.702 + 0.004 * sin(s), unit: "KOHM", decimals: 3)
        case "DIODE": return Value(v: 0.612, unit: "V", decimals: 3)
        case "CAP": return Value(v: 47.3, unit: "UF", decimals: 1)
        case "TEMP": return Value(v: 24.6 + sin(s / 20), unit: "DEG", decimals: 1)
        case "DCMA": return Value(v: 18.42 + sin(s), unit: "MA", decimals: 2)
        case "ACMA": return Value(v: 3.1, unit: "MA", decimals: 2)
        case "DC10A": return Value(v: 1.284, unit: "A", decimals: 3)
        case "AC10A": return Value(v: 0.512, unit: "A", decimals: 3)
        default: return Value(v: 12.0 + 0.35 * sin(s / 3) + 0.04 * sin(s * 2.7), unit: "V", decimals: 3)
        }
    }

    static func fixed(_ v: Double, _ d: Int) -> String { String(format: "%.\(d)f", v) }

    /// "2.5k", "1M", "3.3V", "25%" -> number (like remote_parse_number).
    static func parseSi(_ arg: String, unit: String) -> Double? {
        let s = arg.trimmingCharacters(in: .whitespaces)
        guard let m = s.wholeMatch(of: /(\d+(?:[.,]\d+)?)([kKMm]?)([A-Za-z%]*)/) else { return nil }
        let suffix = String(m.3)
        guard suffix.isEmpty || suffix.uppercased() == unit else { return nil }
        let mult: Double = ["k": 1e3, "K": 1e3, "M": 1e6, "m": 1e-3][String(m.2)] ?? 1
        return (Double(m.1.replacingOccurrences(of: ",", with: ".")) ?? 0) * mult
    }

    public enum Reply {
        case text(String)
        case block(Data)
    }

    /// One command line -> reply line (with "\n") or block.
    public func execute(_ line: String) -> Reply {
        let parts = line.trimmingCharacters(in: .whitespaces).split(separator: " ", maxSplits: 1).map(String.init)
        guard let first = parts.first else { return .text("") }
        let c = first.uppercased()
        let arg = parts.count > 1 ? parts[1].trimmingCharacters(in: .whitespaces) : ""
        let onOff = arg.uppercased() == "ON" || arg == "1"
        let validOnOff = ["ON", "OFF", "1", "0"].contains(arg.uppercased())
        switch c {
        case "*IDN?": return .text("OpenScope,F2C23T,HW4.0,v2026.10.1-u10 (demo)\n")
        case "DEMO:SIGNAL":
            guard Self.signals.contains(arg.uppercased()) else { return .text("ERR unknown signal\n") }
            signal = arg.uppercased()
            return .text("OK\n")
        case "ARB:LOAD":
            guard let v = Int(arg), (2...2048).contains(v) else { return .text("ERR out of range\n") }
            arbPending = []
            arbExpected = v
            return .text("OK\n")
        case "ARB:DATA":
            guard var pending = arbPending else { return .text("ERR not available now\n") }
            guard arg.wholeMatch(of: /([0-9A-Fa-f]{2}){1,40}/) != nil else { return .text("ERR bad number\n") }
            guard pending.count + arg.count / 2 <= arbExpected else { return .text("ERR out of range\n") }
            var i = arg.startIndex
            while i < arg.endIndex {
                let j = arg.index(i, offsetBy: 2)
                pending.append(UInt8(arg[i..<j], radix: 16) ?? 0)
                i = j
            }
            arbPending = pending
            return .text("OK\n")
        case "ARB:END":
            guard let pending = arbPending else { return .text("ERR not available now\n") }
            arbPending = nil
            guard pending.count == arbExpected else { return .text("ERR out of range\n") }
            arbSamples = pending
            arbSource = "USB"
            gen.wave = "ARB"
            return .text("OK\n")
        case "ARB:SAVE":
            guard arbSamples != nil else { return .text("ERR not available now\n") }
            arbSaved += 1
            return .text(String(format: "OK ARB_%02d.CSV\n", arbSaved))
        case "ARB?": return .text("N=\(arbSamples?.count ?? 0) SRC=\(arbSource)\n")
        case "MEAS:STREAM":
            guard validOnOff else { return .text("ERR expected ON or OFF\n") }
            streamOn = onOff
            return .text("OK\n")
        case "MEAS:STREAM?": return .text(streamOn ? "1\n" : "0\n")
        case "SCREENSHOT:RLE?": return .block(demoScreen())
        case "WAVE?":
            guard screen == "SCOPE" else { return .text("ERR no captured frame (open the scope screen)\n") }
            return .block(Data(waveCsv().utf8))
        case "BODE?": return .block(Data(Self.demoBode().utf8))
        case "SCOPE:RUN", "SCOPE:STOP":
            guard screen == "SCOPE" else { return .text("ERR not available now\n") }
            scopeRun = c == "SCOPE:RUN"
            return .text("OK\n")
        case "SCOPE:RUN?": return .text(screen == "SCOPE" && scopeRun ? "1\n" : "0\n")
        case "GEN:WAVE":
            guard Cmd.waves.contains(arg.uppercased()) else { return .text("ERR unknown wave\n") }
            gen.wave = arg.uppercased()
            return .text("OK\n")
        case "GEN:FREQ":
            guard let v = Self.parseSi(arg, unit: "HZ") else { return .text("ERR bad number\n") }
            guard (1...2e6).contains(v) else { return .text("ERR out of range\n") }
            gen.freq = v.rounded()
            return .text("OK\n")
        case "GEN:DUTY":
            guard let v = Self.parseSi(arg, unit: "%") else { return .text("ERR bad number\n") }
            guard (1...100).contains(v) else { return .text("ERR out of range\n") }
            gen.duty = Int(v.rounded())
            return .text("OK\n")
        case "GEN:AMP":
            guard let v = Self.parseSi(arg, unit: "V") else { return .text("ERR bad number\n") }
            guard (0.1...3.3).contains(v) else { return .text("ERR out of range\n") }
            gen.amp = (v * 10).rounded() / 10
            return .text("OK\n")
        case "GEN:OUT":
            guard validOnOff else { return .text("ERR expected ON or OFF\n") }
            gen.out = onOff
            return .text("OK\n")
        case "KEY": return .text(key(arg.uppercased()))
        case "LOG?":
            let n = log.active ? Int(now().timeIntervalSince(log.started) / Double(log.interval)) + 1 : 0
            return .text("REC=\(log.active ? 1 : 0) INT=\(log.interval) N=\(n) FILES=\(log.files)\n")
        case "LOG:START":
            guard let v = arg.isEmpty ? 1 : Self.parseSi(arg, unit: "S") else { return .text("ERR bad number\n") }
            guard (1...3600).contains(v) else { return .text("ERR out of range\n") }
            guard screen == "DMM" else { return .text("ERR not available now\n") }
            log = (true, Int(v.rounded()), now(), log.files)
            return .text("OK\n")
        case "LOG:STOP":
            if log.active { log.files += 1 }
            log.active = false
            return .text("OK\n")
        case "SCREEN?": return .text("\(screen)\n")
        case "SCREEN":
            guard Self.screens.contains(arg.uppercased()) else { return .text("ERR unknown screen\n") }
            screen = arg.uppercased()
            return .text("OK\n")
        case "MEAS:MODE":
            guard Self.modes.contains(arg.uppercased()) else { return .text("ERR unknown mode\n") }
            mode = arg.uppercased()
            screen = "DMM"
            flags = ["HOLD": false, "REL": false, "LOCK": false]
            resetStats()
            return .text("OK\n")
        case "MEAS:MODE?": return .text("\(mode)\n")
        case "MEAS:HOLD", "MEAS:REL", "MEAS:LOCK":
            guard screen == "DMM" else { return .text("ERR not available now\n") }
            let name = String(c.dropFirst(5))
            if name == "HOLD" && onOff { held = reading() }
            if name == "REL" && onOff { ref = reading().v }
            flags[name] = onOff
            return .text("OK\n")
        case "MEAS:STAT:RESET":
            resetStats()
            return .text("OK\n")
        case "MEAS:ALL?": return .text("\(measAll())\n")
        case "MEAS:TOL":
            tol = arg.uppercased() == "OFF" ? "OFF" : "\(arg.replacingOccurrences(of: "%", with: ""))%"
            return .text("OK\n")
        case "MEAS:TOL?":
            guard flags["REL"] == true, tol != "OFF" else { return .text("TOL=\(tol) DEV=- SORT=NONE\n") }
            let dev = ref == 0 ? 0 : (reading().v - ref) / ref * 100
            let limit = Double(tol.dropLast()) ?? 0
            let verdict = abs(dev) <= limit ? "PASS" : (dev < 0 ? "LOW" : "HIGH")
            return .text(String(format: "TOL=%@ DEV=%+.2f%% SORT=%@\n", tol, dev, verdict))
        case "MEAS:ESERIES?":
            return .text(mode == "RES" ? "E24=4.7k E96=4.75k\n" : "NONE\n")
        case "MEAS:BREAKS?": return .text(mode == "DIODE" ? "0\n" : "NONE\n")
        case "GEN?":
            return .text("WAVE=\(gen.wave) FREQ=\(Int(gen.freq)) DUTY=\(gen.duty) AMP=\(Self.fixed(gen.amp, 1)) OUT=\(gen.out ? "ON" : "OFF") SWEEP=0 FM=0\n")
        case "SYS?": return .text("LOAD=41 PEAK=58 RENDER=11.8 FRAME=0.0 BATT=3920 PCT=76 CHG=0\n")
        case "SCREENSHOT?": return .block(Self.demoBmp())
        case "BOOTLOADER":
            return .text(arg.uppercased() == "CONFIRM" ? "OK entering bootloader\n" : "ERR this erases the app start; send: BOOTLOADER CONFIRM\n")
        default: return .text("ERR unknown command, try HELP\n")
        }
    }

    func key(_ spec: String) -> String {
        let p = spec.split(separator: " ").map(String.init)
        let name = p.first ?? ""
        let long = p.count > 1 && p[1] == "LONG"
        if long, let n = ["F1", "F2", "F3", "F4"].firstIndex(of: name) {
            screen = ["DMM", "SCOPE", "GEN", "SETTINGS"][n]
        } else if name == "MENU" {
            screen = screen == "MENU" ? "DMM" : "MENU"
        } else if name == "OK" && screen == "DMM" {
            flags["HOLD"] = !(flags["HOLD"] ?? false)
            if flags["HOLD"] == true { held = reading() }
        } else if !Self.keys.contains(name) {
            return "ERR unknown key\n"
        }
        return "OK\n"
    }

    public func measAll() -> String {
        if screen != "DMM" { return ";;\(mode);;;;;;0;OTHER" }
        if mode == "LIVE" { return "L1UE;;LIVE;;;;;;0;DMM" }
        let r = (flags["HOLD"] == true ? held : nil) ?? reading()
        let shown = flags["REL"] == true ? r.v - ref : r.v
        if flags["HOLD"] != true {
            stats.n += 1
            stats.sum += r.v
            stats.min = min(stats.min, r.v)
            stats.max = max(stats.max, r.v)
        }
        let live = reading()
        let hazard = live.unit == "V" && ((mode == "ACV" && live.v >= 30) || live.v >= 60) ? "D" : (live.unit == "V" && live.v >= 30 ? "W" : "")
        let f = "\(flags["HOLD"] == true ? "H" : "")\(flags["REL"] == true ? "R" : "")\(flags["LOCK"] == true ? "L" : "")\(hazard)"
        let st = stats.n > 0
            ? "\(Self.fixed(stats.min, r.decimals));\(Self.fixed(stats.sum / Double(stats.n), r.decimals));\(Self.fixed(stats.max, r.decimals));\(r.unit);\(stats.n)"
            : ";;;;0"
        return "\(Self.fixed(shown, r.decimals));\(r.unit);\(mode);\(f);\(st);DMM"
    }

    func genSample(_ ph: Double, _ amp: Double) -> Double {
        let frac = (ph / (2 * .pi)).truncatingRemainder(dividingBy: 1)
        let f = frac < 0 ? frac + 1 : frac
        switch gen.wave {
        case "SQUARE": return f < Double(gen.duty) / 100 ? amp : -amp
        case "TRI": return 2 * amp / .pi * asin(sin(ph))
        case "SAW": return amp * (2 * f - 1)
        case "DC": return amp
        case "ARB":
            guard let a = arbSamples, !a.isEmpty else { return 0 }
            return (Double(a[min(a.count - 1, Int(f * Double(a.count)))]) - 127.5) / 127.5 * amp
        default: return amp * sin(ph)
        }
    }

    /// The generator output looped back into CH1, a 1 kHz square on CH2; other
    /// DEMO:SIGNAL settings show a diode under the curve tracer, a load drawing
    /// current, or serial buses for the decoders.
    func waveCsv() -> String {
        let n = 2048
        let digital: Double? = ["UART": 1000.0, "I2C": 500, "SPI": 250][signal]
        let f = gen.freq
        let sampleNs = digital ?? max(20, (1e9 / (f * 200)).rounded())
        let amp = gen.amp * 1000 / 2
        let phase0 = seconds * 0.7
        func noise(_ i: Int) -> Double { 6 * sin(Double(i) * 12.9898) }
        var ch1 = [Double](repeating: 0, count: n)
        var ch2 = [Double](repeating: 0, count: n)
        for i in 0..<n {
            let t = Double(i) * sampleNs / 1e9
            let ph = 2 * .pi * f * t + phase0
            ch1[i] = (gen.out ? genSample(ph, amp) : 0) + noise(i)
            ch2[i] = sin(2 * .pi * 1000 * t) >= 0 ? 1650 : -1650
            if signal == "VI" {
                let v = ch1[i] / 1000
                ch2[i] = v > 0.55 ? (v - 0.55) * 1000 * 0.9 : v * 2
            } else if signal == "POWER" {
                ch2[i] = amp * 0.6 * sin(ph - .pi / 6) + noise(i + 7)
            }
        }
        let shift = Int(seconds / 0.7) % 300
        if signal == "UART" {
            ch1 = Self.synthUart(Array("OpenScope\r\n".utf8), baud: 115200, sampleNs: sampleNs, n: n, idleBits: 3 + shift % 5)
        } else if signal == "I2C" {
            (ch1, ch2) = Self.synthI2c(addr: 0x48, bytes: [0x01, UInt8(0x60 + shift % 16)], bitSamples: 20, n: n)
        } else if signal == "SPI" {
            (ch1, ch2) = Self.synthSpi([0x9F, 0xEF, 0x40, 0x18, UInt8(shift & 0xFF)], bitSamples: 16, n: n)
        }
        var lines = [
            "# OpenScope F2C23T waveform v2026.10.1-u10 (demo)",
            "# sample_ns=\(Int(sampleNs)) ch1_mV_div=\(digital != nil ? 1000 : 500) ch2_mV_div=1000 window_start=0",
            "index,time_us,ch1_mV,ch2_mV",
        ]
        lines.reserveCapacity(n + 3)
        for i in 0..<n {
            lines.append("\(i),\(String(format: "%.3f", Double(i) * sampleNs / 1000)),\(Int(ch1[i].rounded())),\(Int(ch2[i].rounded()))")
        }
        return lines.joined(separator: "\r\n") + "\r\n"
    }

    // ---- bus synthesis for the decoder demo (3.3 V logic, idle high) ----

    static func synthUart(_ bytes: [UInt8], baud: Double, sampleNs: Double, n: Int, idleBits: Int) -> [Double] {
        var bits: [Int] = Array(repeating: 1, count: idleBits)
        for b in bytes {
            bits.append(0)
            for k in 0..<8 { bits.append(Int(b >> k) & 1) }
            bits.append(1)
        }
        let perBit = 1e9 / baud / sampleNs
        return (0..<n).map { i in
            let bit = Int(Double(i) / perBit)
            return bit < bits.count ? Double(bits[bit]) * 3300 : 3300
        }
    }

    static func synthI2c(addr: UInt8, bytes: [UInt8], bitSamples: Int, n: Int) -> ([Double], [Double]) {
        var scl: [Double] = []
        var sda: [Double] = []
        func push(_ c: Double, _ d: Double, _ k: Int) {
            for _ in 0..<k {
                scl.append(c)
                sda.append(d)
            }
        }
        let h = bitSamples / 2
        push(3300, 3300, bitSamples)
        push(3300, 0, h)   // start: SDA falls while SCL is high
        func byte(_ b: UInt8) {
            for k in (0..<8).reversed() {
                let d: Double = (b >> k) & 1 == 1 ? 3300 : 0
                push(0, d, h)
                push(3300, d, h)
            }
            push(0, 0, h)   // ACK
            push(3300, 0, h)
        }
        byte(addr << 1)
        bytes.forEach(byte)
        push(0, 0, h)
        push(3300, 0, h)
        push(3300, 3300, h)   // stop
        while scl.count < n { push(3300, 3300, 1) }
        return (Array(scl.prefix(n)), Array(sda.prefix(n)))
    }

    static func synthSpi(_ bytes: [UInt8], bitSamples: Int, n: Int) -> ([Double], [Double]) {
        var clk: [Double] = []
        var mosi: [Double] = []
        let h = bitSamples / 2
        for b in bytes {
            for k in (0..<8).reversed() {
                let d: Double = (b >> k) & 1 == 1 ? 3300 : 0
                for _ in 0..<h { clk.append(0); mosi.append(d) }
                for _ in 0..<h { clk.append(3300); mosi.append(d) }
            }
            for _ in 0..<(bitSamples * 2) { clk.append(0); mosi.append(0) }
        }
        while clk.count < n { clk.append(0); mosi.append(0) }
        return (Array(clk.prefix(n)), Array(mosi.prefix(n)))
    }

    /// A first-order low-pass with a 5 kHz corner, 100 Hz .. 100 kHz.
    static func demoBode() -> String {
        var rows = ["# OpenScope F2C23T Bode plot v2026.10.1-u10 (demo), points 40", "freq_hz,gain_db,phase_deg"]
        for i in 0..<40 {
            let f = (100 * pow(1000.0, Double(i) / 39)).rounded()
            let r = f / 5000
            rows.append("\(Int(f)),\(fixed(-10 * log10(1 + r * r), 2)),\(fixed(-atan(r) * 180 / .pi, 1))")
        }
        return rows.joined(separator: "\r\n") + "\r\n"
    }

    /// A plausible device screen (header, big reading, chips) as R565.
    func demoScreen() -> Data {
        let w = 320, h = 240
        var px = [UInt16](repeating: 0, count: w * h)
        func rgb(_ r: Int, _ g: Int, _ b: Int) -> UInt16 { UInt16(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)) }
        func rect(_ x: Int, _ y: Int, _ rw: Int, _ rh: Int, _ c: UInt16) {
            for yy in y..<min(h, y + rh) { for xx in x..<min(w, x + rw) { px[yy * w + xx] = c } }
        }
        rect(0, 0, w, h, rgb(9, 11, 15))
        rect(0, 0, w, 22, rgb(4, 6, 9))
        let accent = ["DMM": rgb(255, 176, 0), "SCOPE": rgb(47, 211, 230), "GEN": rgb(179, 136, 255)][screen] ?? rgb(255, 122, 69)
        rect(0, 0, 40, 21, accent)
        rect(6, 30, 308, 150, rgb(17, 21, 27))
        rect(6, 30, 2, 150, accent)
        let text = screen == "DMM" ? Self.fixed(reading().v, 3) : screen
        var x = 40
        let fg = rgb(232, 236, 241)
        for ch in text.prefix(8) {
            if ch == "." {
                rect(x, 140, 6, 6, fg)
                x += 14
                continue
            }
            rect(x, 70, 26, 4, fg)
            rect(x, 106, 26, 4, fg)
            rect(x, 142, 26, 4, fg)
            rect(x, 70, 4, 76, fg)
            rect(x + 22, 70, 4, 76, fg)
            x += 34
        }
        for i in 0..<4 { rect(6 + i * 78, 200, 72, 34, i == 0 ? accent : rgb(26, 32, 40)) }
        return ScreenImage.encodeRLE565(width: w, height: h, pixels565: px)
    }

    /// 320x240 24-bit BMP with a dark gradient and a fake trace.
    static func demoBmp() -> Data {
        let w = 320, h = 240, row = w * 3
        var d = [UInt8](repeating: 0, count: 54 + row * h)
        func u32(_ o: Int, _ v: Int) { for k in 0..<4 { d[o + k] = UInt8((v >> (8 * k)) & 0xFF) } }
        d[0] = 0x42
        d[1] = 0x4D
        u32(2, d.count)
        u32(10, 54)
        u32(14, 40)
        u32(18, w)
        u32(22, h)
        d[26] = 1
        d[28] = 24
        for y in 0..<h {
            for x in 0..<w {
                let i = 54 + y * row + x * 3
                let on = abs(Int((Double(h) / 2 + 50 * sin(Double(x) / 25)).rounded()) - y) < 2
                d[i] = on ? 230 : UInt8(20 + (x >> 4))
                d[i + 1] = on ? 200 : UInt8(14 + (y >> 4))
                d[i + 2] = on ? 60 : 10
            }
        }
        return Data(d)
    }
}

/// Byte transport around DemoFirmware: replies after a few milliseconds,
/// stream lines every 330 ms while MEAS:STREAM is on.
public final class DemoTransport: ByteTransport, @unchecked Sendable {
    public let firmware: DemoFirmware
    private let queue = DispatchQueue(label: "openscope.demo")
    private var rx = ""
    private var onData: (@Sendable (Data) -> Void)?
    private var onClose: (@Sendable () -> Void)?
    private var timer: DispatchSourceTimer?

    public init(firmware: DemoFirmware = DemoFirmware()) {
        self.firmware = firmware
    }

    public func start(onData: @escaping @Sendable (Data) -> Void, onClose: @escaping @Sendable () -> Void) throws {
        queue.sync {
            self.onData = onData
            self.onClose = onClose
            firmware.streamOn = false   // like the firmware: a new session starts without the stream
            let t = DispatchSource.makeTimerSource(queue: queue)
            t.schedule(deadline: .now() + .milliseconds(330), repeating: .milliseconds(330))
            t.setEventHandler { [weak self] in
                guard let self, self.firmware.streamOn, self.firmware.screen == "DMM" else { return }
                self.onData?(Data("=\(self.firmware.measAll())\n".utf8))
            }
            t.resume()
            timer = t
        }
    }

    public func write(_ data: Data) throws {
        queue.async { [weak self] in
            guard let self, self.onData != nil else { return }
            self.rx += String(decoding: data, as: UTF8.self)
            while let nl = self.rx.firstIndex(where: { $0 == "\n" || $0 == "\r" }) {
                let line = String(self.rx[..<nl])
                self.rx = String(self.rx[self.rx.index(after: nl)...])
                guard !line.trimmingCharacters(in: .whitespaces).isEmpty else { continue }
                let bytes: Data
                switch self.firmware.execute(line) {
                case .text(let s): bytes = Data(s.utf8)
                case .block(let b):
                    let len = String(b.count)
                    bytes = Data("#\(len.count)\(len)".utf8) + b + Data([0x0A])
                }
                if !bytes.isEmpty {
                    self.queue.asyncAfter(deadline: .now() + .milliseconds(5)) { [weak self] in self?.onData?(bytes) }
                }
            }
        }
    }

    public func close() {
        queue.async { [weak self] in
            guard let self else { return }
            self.timer?.cancel()
            self.timer = nil
            self.firmware.streamOn = false
            self.onData = nil
            let cb = self.onClose
            self.onClose = nil
            cb?()
        }
    }
}
