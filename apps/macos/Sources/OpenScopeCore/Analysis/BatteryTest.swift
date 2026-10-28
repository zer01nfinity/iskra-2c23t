// Battery discharge test from the reading stream.
//   current mode: the meter measures the discharge current (A / mA range);
//                 Wh uses the nominal cell voltage.
//   load mode:    the meter measures the cell voltage across a known load
//                 resistor; I = V / R, P = V² / R, and the test stops at the
//                 cut-off voltage.
// Charge and energy are integrated with trapezoids on the sample times; a gap
// longer than `maxGapS` (cable out, meter off) is not bridged.
import Foundation

public struct BatteryConfig: Equatable, Sendable, Codable {
    public enum Mode: String, Sendable, Codable, CaseIterable { case load, current }

    public var mode: Mode
    public var loadOhm: Double
    public var nominalV: Double
    public var cutoffV: Double
    public var maxGapS: Double
    /// Readings at or below the cut-off needed in a row to stop.
    public var confirm: Int

    public init(mode: Mode = .load, loadOhm: Double = 10, nominalV: Double = 3.7, cutoffV: Double = 3.0,
                maxGapS: Double = 10, confirm: Int = 3) {
        self.mode = mode
        self.loadOhm = loadOhm
        self.nominalV = nominalV
        self.cutoffV = cutoffV
        self.maxGapS = maxGapS
        self.confirm = confirm
    }
}

public struct BatteryRow: Equatable, Sendable {
    /// ms
    public var t: Double
    public var volts: Double
    public var amps: Double
    public var watts: Double
    /// Totals so far.
    public var mAh: Double
    public var wh: Double
}

public enum BatteryError: Error, Equatable, LocalizedError {
    case badLoad

    public var errorDescription: String? { "load resistance must be > 0" }
}

public struct BatteryTest: Equatable, Sendable {
    public enum End: String, Sendable { case stopped, cutoff }

    public static let maxRows = 1_000_000

    public private(set) var config: BatteryConfig
    public private(set) var active = false
    /// Why the last test ended; nil while running or before the first one.
    public private(set) var done: End?
    /// ms
    public private(set) var start: Double?
    public private(set) var last: BatteryRow?
    public private(set) var mAh = 0.0
    public private(set) var wh = 0.0
    public private(set) var rows: [BatteryRow] = []
    /// Readings of another quantity (ignored).
    public private(set) var skipped = 0
    public private(set) var belowCount = 0
    public private(set) var minV: Double?

    public init(_ config: BatteryConfig = BatteryConfig()) {
        self.config = config
    }

    public mutating func reset() {
        self = BatteryTest(config)
    }

    /// Changes the settings; refused (false) while a test runs.
    @discardableResult
    public mutating func configure(_ config: BatteryConfig) -> Bool {
        if active { return false }
        self.config = config
        return true
    }

    /// Edits the settings in place (like the JS `configure(patch)`); refused while running.
    @discardableResult
    public mutating func configure(_ change: (inout BatteryConfig) -> Void) -> Bool {
        var c = config
        change(&c)
        return configure(c)
    }

    /// `now` in ms.
    public mutating func begin(now: Double) throws {
        if config.mode == .load && !(config.loadOhm > 0) { throw BatteryError.badLoad }
        reset()
        active = true
        start = now
    }

    public mutating func stop(_ reason: End = .stopped) {
        guard active else { return }
        active = false
        done = reason
    }

    /// Adds a reading (`t` ms, `v` in base units). Returns `.cutoff` when the
    /// test just ended at the cut-off voltage.
    @discardableResult
    public mutating func add(t: Double, v: Double, base: String) -> End? {
        guard active else { return nil }
        let c = config
        let volts: Double
        let amps: Double
        if c.mode == .current {
            guard base == "A" else {
                skipped += 1
                return nil
            }
            amps = abs(v)
            volts = c.nominalV
        } else {
            guard base == "V" else {
                skipped += 1
                return nil
            }
            volts = v
            amps = volts / c.loadOhm
        }
        let watts = volts * amps
        if let prev = last {
            let dt = (t - prev.t) / 1000
            if dt > 0 && dt <= c.maxGapS {
                mAh += (prev.amps + amps) / 2 * dt * 1000 / 3600
                wh += (prev.watts + watts) / 2 * dt / 3600
            }
        }
        let row = BatteryRow(t: t, volts: volts, amps: amps, watts: watts, mAh: mAh, wh: wh)
        last = row
        rows.append(row)
        if rows.count > Self.maxRows { rows.removeFirst() }
        if c.mode == .load {
            minV = minV.map { Swift.min($0, volts) } ?? volts
            belowCount = volts <= c.cutoffV ? belowCount + 1 : 0
            if belowCount >= c.confirm {
                stop(.cutoff)
                return .cutoff
            }
        }
        return nil
    }

    @discardableResult
    public mutating func add(_ sample: MeterSample?) -> End? {
        guard let sample else { return nil }
        return add(t: sample.t, v: sample.v, base: sample.base)
    }

    /// Seconds since the start (up to the last reading once stopped).
    public func elapsedS(now: Double) -> Double {
        guard let start else { return 0 }
        let end = active ? now : (last?.t ?? start)
        return Swift.max(0, (end - start) / 1000)
    }

    /// time,elapsed_s,voltage_v,current_a,power_w,charge_mah,energy_wh
    public var csv: String {
        var lines = ["time,elapsed_s,voltage_v,current_a,power_w,charge_mah,energy_wh"]
        let t0 = start ?? 0
        for r in rows {
            lines.append([
                JSFormat.isoTimestamp(ms: r.t),
                JSFormat.fixed((r.t - t0) / 1000, 1),
                JSFormat.fixed(r.volts, 4),
                JSFormat.fixed(r.amps, 5),
                JSFormat.fixed(r.watts, 5),
                JSFormat.fixed(r.mAh, 3),
                JSFormat.fixed(r.wh, 5),
            ].joined(separator: ","))
        }
        return lines.joined(separator: "\n") + "\n"
    }

    /// 3723.9 -> "01:02:03"
    public static func hms(_ seconds: Double) -> String {
        let s = seconds.isFinite ? Int(Swift.max(-1e15, Swift.min(1e15, seconds)).rounded(.down)) : 0
        return String(format: "%02ld:%02ld:%02ld", s / 3600, (s % 3600) / 60, s % 60)
    }
}
