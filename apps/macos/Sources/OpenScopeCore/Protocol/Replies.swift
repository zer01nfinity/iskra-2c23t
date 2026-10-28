// Parsers for the firmware's text replies (docs/REMOTE.md; the golden lines
// in tests/fixtures/remote_replies.txt are checked by ProtocolTests).
import Foundation

public func isErrorReply(_ line: String) -> Bool { line.hasPrefix("ERR") }

public struct IDN: Equatable, Sendable, Codable {
    public var model: String
    public var hw: String
    public var version: String
    /// [year, month, patch, u-release]
    public var build: [Int]

    public init(model: String, hw: String, version: String, build: [Int]) {
        self.model = model
        self.hw = hw
        self.version = version
        self.build = build
    }

    /// "OpenScope,F2C23T,HW4.0,v2026.10.1-u7"
    public init?(line: String) {
        let f = line.split(separator: ",", omittingEmptySubsequences: false).map(String.init)
        guard f.count >= 4, f[0] == "OpenScope" else { return nil }
        model = f[1]
        hw = f[2]
        version = f[3...].joined(separator: ",")
        let re = /^v?(\d+)\.(\d+)\.(\d+)(?:-u(\d+))?/
        if let m = f[3].firstMatch(of: re) {
            build = [Int(m.1) ?? 0, Int(m.2) ?? 0, Int(m.3) ?? 0, m.4.flatMap { Int($0) } ?? 0]
        } else {
            build = [0, 0, 0, 0]
        }
    }

    public func atLeast(_ b: [Int]) -> Bool {
        for i in 0..<4 where build[i] != b[i] { return build[i] > b[i] }
        return true
    }
}

/// What the firmware supports, decided from *IDN? rather than from errors.
public struct Capabilities: Equatable, Sendable {
    public var measAll = false
    public var bootloader = false
    public var rawAndSys = false
    /// MEAS:STREAM, SCREENSHOT:RLE?, BODE?, LOG:*
    public var u8 = false
    /// ARB:*, MEAS:TOL, MEAS:ESERIES?, MEAS:BREAKS?
    public var u9 = false

    public init() {}

    public init(_ idn: IDN?) {
        guard let idn else { return }
        measAll = idn.atLeast([2026, 10, 1, 3])
        bootloader = idn.atLeast([2026, 10, 1, 4]) && idn.hw == "HW4.0"
        rawAndSys = idn.atLeast([2026, 10, 1, 6])
        u8 = idn.atLeast([2026, 10, 1, 8])
        u9 = idn.atLeast([2026, 10, 1, 9])
    }
}

public struct MeterFlags: Equatable, Sendable, Codable {
    public var hold = false
    public var rel = false
    public var lock = false
    /// 0 none, 1 >= 30 V, 2 dangerous voltage
    public var hazard = 0

    public init(hold: Bool = false, rel: Bool = false, lock: Bool = false, hazard: Int = 0) {
        self.hold = hold
        self.rel = rel
        self.lock = lock
        self.hazard = hazard
    }

    init(letters s: String) {
        hold = s.contains("H")
        rel = s.contains("R")
        lock = s.contains("L")
        hazard = s.contains("D") ? 2 : (s.contains("W") ? 1 : 0)
    }
}

public struct MeterStats: Equatable, Sendable, Codable {
    public var min: String
    public var avg: String
    public var max: String
    public var unit: String
    public var count: Int
}

/// One multimeter reading as the meter shows it (MEAS:ALL? or a stream line).
public struct MeterReading: Equatable, Sendable, Codable {
    public var value: String
    public var unit: String
    public var mode: String
    public var flags: MeterFlags
    public var stats: MeterStats?
    /// The meter is on its multimeter screen.
    public var dmm: Bool

    public init(value: String, unit: String, mode: String, flags: MeterFlags = MeterFlags(),
                stats: MeterStats? = nil, dmm: Bool = true) {
        self.value = value
        self.unit = unit
        self.mode = mode
        self.flags = flags
        self.stats = stats
        self.dmm = dmm
    }

    /// MEAS:ALL?  value;unit;mode;flags;min;avg;max;statunit;count;DMM|OTHER
    public init?(measAll line: String) {
        guard !isErrorReply(line) else { return nil }
        let f = line.split(separator: ";", omittingEmptySubsequences: false).map(String.init)
        guard f.count >= 10 else { return nil }
        value = f[0]
        unit = f[1]
        mode = f[2]
        flags = MeterFlags(letters: f[3])
        let count = Int(f[8]) ?? 0
        stats = count > 0 ? MeterStats(min: f[4], avg: f[5], max: f[6], unit: f[7], count: count) : nil
        dmm = f[9] == "DMM"
    }

    /// Value in base units (V, A, Ω, F, °C), nil for OPEN / OL / text.
    public var baseValue: Double? { Units.toBase(value, unit) }
    public var baseUnit: String { Units.info(unit).base }
}

public enum Replies {
    public static let modes: Set<String> = ["AUTO", "DCV", "ACV", "RES", "DIODE", "CAP", "LIVE", "CONT", "TEMP",
                                            "AC10A", "DC10A", "ACMA", "DCMA"]

    /// MEAS?  "<value>[ <unit>] <MODE>[ HOLD][ REL][ LOCK]" or "NONE"
    public static func meas(_ line: String) -> MeterReading? {
        if isErrorReply(line) { return nil }
        if line == "NONE" { return MeterReading(value: "", unit: "", mode: "") }
        var p = line.split(separator: " ").map(String.init)
        guard !p.isEmpty else { return nil }
        let value = p.removeFirst()
        let unit = (!p.isEmpty && !modes.contains(p[0])) ? p.removeFirst() : ""
        let mode = p.isEmpty ? "" : p.removeFirst()
        return MeterReading(value: value, unit: unit, mode: mode,
                            flags: MeterFlags(hold: p.contains("HOLD"), rel: p.contains("REL"), lock: p.contains("LOCK")))
    }

    /// MEAS:STAT?  "<min> <avg> <max> <unit> <count>" or "NONE"
    public static func stats(_ line: String) -> MeterStats? {
        if line == "NONE" || isErrorReply(line) { return nil }
        let p = line.split(separator: " ").map(String.init)
        guard p.count >= 5 else { return nil }
        return MeterStats(min: p[0], avg: p[1], max: p[2], unit: p[3], count: Int(p[4]) ?? 0)
    }

    /// "K=V K=V ..." replies (GEN?, SYS?, LOG?, ARB?, MEAS:TOL?)
    public static func keyValues(_ line: String) -> [String: String]? {
        if isErrorReply(line) { return nil }
        var out: [String: String] = [:]
        for part in line.split(whereSeparator: { $0 == " " || $0 == "\t" }) {
            if let eq = part.firstIndex(of: "="), eq != part.startIndex {
                out[String(part[..<eq])] = String(part[part.index(after: eq)...])
            }
        }
        return out
    }
}

public struct GenState: Equatable, Sendable, Codable {
    public var wave: String
    public var freqHz: Double
    public var dutyPercent: Int
    public var ampVolts: Double
    public var output: Bool
    public var sweep: Int
    public var fm: Int

    /// GEN?  WAVE=SINE FREQ=1000 DUTY=50 AMP=3.3 OUT=OFF SWEEP=0 FM=0
    public init?(line: String) {
        guard let kv = Replies.keyValues(line), let w = kv["WAVE"] else { return nil }
        wave = w
        freqHz = Double(kv["FREQ"] ?? "") ?? 0
        dutyPercent = Int(kv["DUTY"] ?? "") ?? 0
        ampVolts = Double(kv["AMP"] ?? "") ?? 0
        output = kv["OUT"] == "ON"
        sweep = Int(kv["SWEEP"] ?? "") ?? 0
        fm = Int(kv["FM"] ?? "") ?? 0
    }
}

public struct SystemInfo: Equatable, Sendable, Codable {
    public var loadPct: Double
    public var peakPct: Double
    public var renderMs: Double
    public var frameMs: Double
    public var batteryMv: Int
    public var batteryPct: Int
    public var charging: Bool

    public init(loadPct: Double = 0, peakPct: Double = 0, renderMs: Double = 0, frameMs: Double = 0,
                batteryMv: Int = 0, batteryPct: Int = 0, charging: Bool = false) {
        self.loadPct = loadPct
        self.peakPct = peakPct
        self.renderMs = renderMs
        self.frameMs = frameMs
        self.batteryMv = batteryMv
        self.batteryPct = batteryPct
        self.charging = charging
    }

    /// SYS?  LOAD=37 PEAK=52 RENDER=12.3 FRAME=45.0 BATT=3950 PCT=80 CHG=0
    public init?(line: String) {
        guard let kv = Replies.keyValues(line), let load = kv["LOAD"] else { return nil }
        loadPct = Double(load) ?? 0
        peakPct = Double(kv["PEAK"] ?? "") ?? 0
        renderMs = Double(kv["RENDER"] ?? "") ?? 0
        frameMs = Double(kv["FRAME"] ?? "") ?? 0
        batteryMv = Int(kv["BATT"] ?? "") ?? 0
        batteryPct = Int(kv["PCT"] ?? "") ?? 0
        charging = kv["CHG"] == "1"
    }
}

public struct LogState: Equatable, Sendable, Codable {
    public var active: Bool
    public var intervalS: Int
    public var samples: Int
    public var files: Int

    /// LOG?  REC=1 INT=1 N=123 FILES=0
    public init?(line: String) {
        guard let kv = Replies.keyValues(line), let rec = kv["REC"] else { return nil }
        active = rec == "1"
        intervalS = Int(kv["INT"] ?? "") ?? 0
        samples = Int(kv["N"] ?? "") ?? 0
        files = Int(kv["FILES"] ?? "") ?? 0
    }
}

public struct ArbState: Equatable, Sendable {
    public var samples: Int
    public var source: String

    /// ARB?  N=1024 SRC=USB|FILE|NONE
    public init?(line: String) {
        guard let kv = Replies.keyValues(line), let n = kv["N"] else { return nil }
        samples = Int(n) ?? 0
        source = kv["SRC"] ?? "NONE"
    }
}

/// MEAS:TOL?  TOL=5% DEV=+0.66% SORT=PASS
public struct SortState: Equatable, Sendable {
    public var tolerance: String
    public var deviation: String?
    public var verdict: String

    public init?(line: String) {
        guard let kv = Replies.keyValues(line), let tol = kv["TOL"] else { return nil }
        tolerance = tol
        let dev = kv["DEV"] ?? "-"
        deviation = dev == "-" ? nil : dev
        verdict = kv["SORT"] ?? "NONE"
    }
}

/// One oscilloscope frame from WAVE? (millivolts per channel).
public struct WaveCapture: Equatable, Sendable {
    public var sampleNs: Double
    public var vdivMv: [Double]
    public var ch1: [Double]
    public var ch2: [Double]

    public init(sampleNs: Double, vdivMv: [Double], ch1: [Double], ch2: [Double]) {
        self.sampleNs = sampleNs
        self.vdivMv = vdivMv
        self.ch1 = ch1
        self.ch2 = ch2
    }

    /// WAVE? CSV: "# sample_ns=20 ch1_mV_div=500 ..." then index,time_us,ch1_mV,ch2_mV
    public init?(csv text: String) {
        var meta: [String: Double] = [:]
        for m in text.matches(of: /(\w+)=(-?\d+)/) {
            meta[String(m.1)] = Double(m.2)
        }
        let rows = text.split(whereSeparator: \.isNewline).map(String.init).filter { !$0.isEmpty && !$0.hasPrefix("#") }
        guard let head = rows.first, head.hasPrefix("index,") else { return nil }
        var a: [Double] = []
        var b: [Double] = []
        a.reserveCapacity(rows.count)
        b.reserveCapacity(rows.count)
        for row in rows.dropFirst() {
            let f = row.split(separator: ",")
            guard f.count >= 4 else { continue }
            a.append(Double(f[2].trimmingCharacters(in: .whitespaces)) ?? 0)
            b.append(Double(f[3].trimmingCharacters(in: .whitespaces)) ?? 0)
        }
        sampleNs = meta["sample_ns"].flatMap { $0 > 0 ? $0 : nil } ?? 1
        vdivMv = [meta["ch1_mV_div"] ?? 0, meta["ch2_mV_div"] ?? 0]
        ch1 = a
        ch2 = b
    }
}

public struct BodePoint: Equatable, Sendable, Codable {
    public var hz: Double
    public var db: Double
    public var deg: Double

    public init(hz: Double, db: Double, deg: Double) {
        self.hz = hz
        self.db = db
        self.deg = deg
    }

    /// BODE? CSV: freq_hz,gain_db,phase_deg
    public static func parse(csv text: String) -> [BodePoint]? {
        let rows = text.split(whereSeparator: \.isNewline).map(String.init).filter { !$0.isEmpty && !$0.hasPrefix("#") }
        guard let head = rows.first, head.hasPrefix("freq_hz,") else { return nil }
        return rows.dropFirst().compactMap { row in
            let f = row.split(separator: ",").map { Double($0.trimmingCharacters(in: .whitespaces)) ?? 0 }
            return f.count >= 3 ? BodePoint(hz: f[0], db: f[1], deg: f[2]) : nil
        }
    }
}
