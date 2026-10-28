// What to show for a reading: big value, unit, the line below it and alerts.
// Pure: returns i18n keys (`key`), the views translate them.
import Foundation

/// Short titles of the meter modes, as on the scope's screen (MODE_TITLE).
public let meterModeTitles: [String: String] = [
    "AUTO": "AUTO",
    "DCV": "DC V",
    "ACV": "AC V",
    "RES": "Ω",
    "DIODE": "DIODE",
    "CAP": "CAP",
    "LIVE": "LIVE",
    "CONT": "CONT",
    "TEMP": "TEMP",
    "AC10A": "AC 10A",
    "DC10A": "DC 10A",
    "ACMA": "AC mA",
    "DCMA": "DC mA",
]

/// What a diode-mode voltage says about the part (thresholds of src/meter.c).
public enum DiodeClass: String, Sendable, CaseIterable {
    case short = "d_short"
    case schottky = "d_schottky"
    case silicon = "d_si"
    case double = "d_double"
    case led = "d_led"
    case high = "d_high"
    case open = "d_open"

    /// Same thresholds as src/meter.c (mV upper bounds).
    static let limits: [(Double, DiodeClass)] = [
        (100, .short), (450, .schottky), (950, .silicon), (1400, .double), (3600, .led),
    ]

    public init(volts: Double) {
        let mv = abs(volts) * 1000
        self = Self.limits.first { mv < $0.0 }?.1 ?? .high
    }

    /// i18n key.
    public var key: String { rawValue }
}

/// The line under the value.
public enum MeterAux: Equatable, Sendable {
    /// AC voltage in dBV (re 1 V) and dBu (re 0.7746 V).
    case db(dbv: Double, dbu: Double)
    case diode(DiodeClass)
    /// Live-wire probe: a phase conductor was found (or not).
    case live(Bool)
    /// "OPEN" outside diode mode.
    case overload
    /// "OL".
    case beyondRange

    /// i18n key ("db", "d_si", "live_yes", ...).
    public var key: String {
        switch self {
        case .db: return "db"
        case .diode(let c): return c.key
        case .live(let yes): return yes ? "live_yes" : "live_no"
        case .overload: return "overload"
        case .beyondRange: return "beyondRange"
        }
    }
}

public enum AlertLevel: String, Sendable {
    case warn, danger
}

public struct MeterAlert: Equatable, Sendable {
    public enum Key: String, Sendable {
        case notDmm
        case liveYes = "live_yes"
        case hvDanger
        case hvWarn
    }

    public var key: Key
    public var level: AlertLevel

    public init(key: Key, level: AlertLevel) {
        self.key = key
        self.level = level
    }
}

/// Colour of the big value.
public enum MeterTone: String, Sendable {
    case plain = ""
    case ok, warn, danger, held
}

/// Everything the meter view draws for one reading.
public struct MeterDisplay: Equatable, Sendable {
    public var title: String
    public var text: String
    public var unit: String
    public var aux: MeterAux?
    public var alert: MeterAlert?
    public var tone: MeterTone

    public init(title: String, text: String = "----", unit: String = "", aux: MeterAux? = nil,
                alert: MeterAlert? = nil, tone: MeterTone = .plain) {
        self.title = title
        self.text = text
        self.unit = unit
        self.aux = aux
        self.alert = alert
        self.tone = tone
    }
}

/// Local fallback for firmware without the W/D flags.
private func hazardOf(_ r: MeterReading, base: String, value v: Double?) -> Int {
    if r.flags.hazard != 0 { return r.flags.hazard }
    guard base == "V", let v, !r.flags.rel else { return 0 }
    let a = abs(v)
    if (r.mode == "DCV" && a >= 60) || (r.mode != "DCV" && a >= 30) { return 2 }
    return a >= 30 ? 1 : 0
}

/// Title, value text, unit, aux line, alert and tone for a reading.
public func describeReading(_ r: MeterReading) -> MeterDisplay { MeterDisplay(reading: r) }

extension MeterDisplay {
    /// Title, value text, unit, aux line, alert and tone for a reading.
    public init(reading r: MeterReading) {
        self = Self.describe(r)
    }

    static func describe(_ r: MeterReading) -> MeterDisplay {
        var out = MeterDisplay(title: meterModeTitles[r.mode] ?? (r.mode.isEmpty ? "—" : r.mode))
        if !r.dmm {
            out.alert = MeterAlert(key: .notDmm, level: .warn)
            return out
        }
        let numeric = Units.isNumeric(r.value)
        let info = Units.info(r.unit)
        let v = numeric ? Units.toBase(r.value, r.unit) : nil
        out.text = r.value.isEmpty ? "----" : r.value
        out.unit = numeric ? info.text : ""

        if r.mode == "LIVE" {
            let live = !r.value.isEmpty && r.value != "L1UE"
            out.text = live ? "LIVE" : "----"
            out.aux = .live(live)
            if live {
                out.alert = MeterAlert(key: .liveYes, level: .danger)
                out.tone = .danger
            }
            return out
        }
        if r.value == "OPEN" || r.value == "OL" {
            out.aux = r.mode == "DIODE" ? .diode(.open) : (r.value == "OL" ? .beyondRange : .overload)
            out.tone = r.mode == "DIODE" ? .plain : .warn
            return out
        }
        guard let v else { return out }

        if r.mode == "ACV", info.base == "V", v > 0 {
            out.aux = .db(dbv: 20 * log10(v), dbu: 20 * log10(v / 0.7746))
        }
        if r.mode == "DIODE", info.base == "V" {
            let cls = DiodeClass(volts: v)
            out.aux = .diode(cls)
            if cls == .short { out.tone = .ok }
        }
        if r.mode == "DIODE", info.base == "Ω", v <= 50 {
            out.aux = .diode(.short)
            out.tone = .ok
        }
        let hazard = hazardOf(r, base: info.base, value: v)
        if hazard == 2 {
            out.alert = MeterAlert(key: .hvDanger, level: .danger)
            out.tone = .danger
        } else if hazard == 1 {
            out.alert = MeterAlert(key: .hvWarn, level: .warn)
        }
        if r.flags.hold, out.tone == .plain { out.tone = .held }
        return out
    }
}

/// One numeric reading for the trend, the recorder, alarms and the battery
/// test. `t` is in milliseconds since 1970 (or any monotonic millisecond clock).
public struct MeterSample: Equatable, Sendable, Codable {
    public var t: Double
    /// Value in base units.
    public var v: Double
    /// V, A, Ω, F, °C
    public var base: String
    /// The value as the meter showed it ("4.700").
    public var raw: String
    /// Display unit of `raw` ("kΩ").
    public var unit: String
    public var mode: String
    public var rel: Bool
    /// Recorder marker text, written into the CSV "note" column.
    public var note: String?

    public init(t: Double, v: Double, base: String, raw: String = "", unit: String = "", mode: String = "",
                rel: Bool = false, note: String? = nil) {
        self.t = t
        self.v = v
        self.base = base
        self.raw = raw
        self.unit = unit
        self.mode = mode
        self.rel = rel
        self.note = note
    }

    /// A sample, or nil when the reading is not a live number (held values
    /// are not new samples).
    public init?(reading r: MeterReading, t: Double) {
        guard r.dmm, !r.flags.hold, let v = Units.toBase(r.value, r.unit) else { return nil }
        let info = Units.info(r.unit)
        self.init(t: t, v: v, base: info.base, raw: r.value, unit: info.text, mode: r.mode, rel: r.flags.rel)
    }
}
