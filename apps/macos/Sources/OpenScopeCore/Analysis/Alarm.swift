// Threshold alarms on the multimeter reading: low / high limits in base units
// (V, A, Ω, F, °C) with hysteresis, so a value sitting on a limit does not
// toggle on every reading. Pure: returns events, the view plays sounds.
import Foundation

public struct AlarmConfig: Equatable, Sendable, Codable {
    public var enabled: Bool
    public var low: Double?
    public var high: Double?
    /// Of the larger |limit|.
    public var hysteresisPct: Double
    /// Only readings of this base unit are checked ("" = any).
    public var base: String

    public init(enabled: Bool = false, low: Double? = nil, high: Double? = nil, hysteresisPct: Double = 1,
                base: String = "") {
        self.enabled = enabled
        self.low = low
        self.high = high
        self.hysteresisPct = hysteresisPct
        self.base = base
    }
}

public struct Alarm: Equatable, Sendable {
    public enum State: String, Sendable { case ok, low, high }

    /// Changing the settings re-arms the alarm.
    public var config = AlarmConfig() {
        didSet { state = .ok }
    }

    public private(set) var state: State = .ok

    public init(_ config: AlarmConfig = AlarmConfig()) {
        self.config = config
    }

    /// Edits the settings in place (like the JS `configure(patch)`) and re-arms.
    public mutating func configure(_ change: (inout AlarmConfig) -> Void) {
        var c = config
        change(&c)
        config = c
        state = .ok
    }

    /// Returns the new state when it changes, else nil.
    @discardableResult
    public mutating func update(_ sample: MeterSample?) -> State? {
        update(v: sample?.v, base: sample?.base)
    }

    /// `v` nil (no reading) or another quantity than `config.base` clears the alarm.
    @discardableResult
    public mutating func update(v: Double?, base: String?) -> State? {
        let c = config
        guard c.enabled, let v, let base, c.base.isEmpty || base == c.base else { return set(.ok) }
        let span = Swift.max(abs(c.low ?? 0), abs(c.high ?? 0), 1e-12)
        let h = span * c.hysteresisPct / 100
        switch state {
        case .high:
            guard let high = c.high, v >= high - h else {
                return set(c.low.map { v < $0 } == true ? .low : .ok)
            }
            return nil
        case .low:
            guard let low = c.low, v <= low + h else {
                return set(c.high.map { v > $0 } == true ? .high : .ok)
            }
            return nil
        case .ok:
            if let high = c.high, v > high { return set(.high) }
            if let low = c.low, v < low { return set(.low) }
            return nil
        }
    }

    private mutating func set(_ s: State) -> State? {
        if s == state { return nil }
        state = s
        return s
    }
}

extension Units {
    /// "4.7k", "10m", "1.5", "2,5", "2M" -> number (SI prefixes, µ/u for
    /// micro; case matters: m milli, M mega).
    public static func parseSi(_ text: String?) -> Double? {
        let re = /\s*(-?\d+(?:[.,]\d+)?)\s*([pnuµmkMG]?)\s*/.asciiOnlyDigits()
        guard let m = (text ?? "").wholeMatch(of: re) else { return nil }
        let mult: [String: Double] = ["p": 1e-12, "n": 1e-9, "u": 1e-6, "µ": 1e-6, "m": 1e-3, "": 1, "k": 1e3,
                                      "M": 1e6, "G": 1e9]
        guard let v = Double(m.1.replacingOccurrences(of: ",", with: ".")), let f = mult[String(m.2)] else { return nil }
        return v * f
    }
}
