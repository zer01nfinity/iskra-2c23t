// Firmware unit tokens, SI conversion and number formatting.
import Foundation

public enum Units {
    public struct Info: Equatable, Sendable {
        public var text: String
        public var factor: Double
        public var base: String
    }

    static let table: [String: Info] = [
        "V": Info(text: "V", factor: 1, base: "V"),
        "MV": Info(text: "mV", factor: 1e-3, base: "V"),
        "A": Info(text: "A", factor: 1, base: "A"),
        "MA": Info(text: "mA", factor: 1e-3, base: "A"),
        "UA": Info(text: "µA", factor: 1e-6, base: "A"),
        "OHM": Info(text: "Ω", factor: 1, base: "Ω"),
        "KOHM": Info(text: "kΩ", factor: 1e3, base: "Ω"),
        "MOHM": Info(text: "MΩ", factor: 1e6, base: "Ω"),   // mega
        "F": Info(text: "F", factor: 1, base: "F"),
        "MF": Info(text: "mF", factor: 1e-3, base: "F"),    // milli
        "UF": Info(text: "µF", factor: 1e-6, base: "F"),
        "NF": Info(text: "nF", factor: 1e-9, base: "F"),
        "DEG": Info(text: "°C", factor: 1, base: "°C"),
    ]

    public static func info(_ token: String) -> Info {
        table[token.uppercased()] ?? Info(text: token, factor: 1, base: token)
    }

    public static func isNumeric(_ s: String) -> Bool {
        s.trimmingCharacters(in: .whitespaces).wholeMatch(of: /-?\d+(\.\d+)?/) != nil
    }

    /// Value in base units (V, A, Ω, F, °C) or nil.
    public static func toBase(_ value: String, _ token: String) -> Double? {
        guard isNumeric(value), let v = Double(value.trimmingCharacters(in: .whitespaces)) else { return nil }
        return v * info(token).factor
    }

    static let prefixes: [(Double, String)] = [
        (1e9, "G"), (1e6, "M"), (1e3, "k"), (1, ""), (1e-3, "m"), (1e-6, "µ"), (1e-9, "n"), (1e-12, "p"),
    ]

    /// 0.004712 V -> "4.712 mV" with `digits` significant digits; trailing zeros
    /// kept when `fixed` is set (axis labels with a common step).
    public static func si(_ v: Double?, _ base: String, digits: Int = 4, fixed: Bool = false) -> String {
        guard let v, v.isFinite else { return "—" }
        if base == "°C" || base.isEmpty {
            return "\(String(format: "%.\(max(0, digits - 3))f", v)) \(base)".trimmingCharacters(in: .whitespaces)
        }
        let a = abs(v)
        let (f, p) = a == 0 ? (1.0, "") : (prefixes.first { a >= $0.0 * 0.99995 } ?? prefixes[prefixes.count - 1])
        let scaled = v / f
        var text = precision(scaled, digits)
        if !fixed, let d = Double(text) {
            text = trimmed(d)
        }
        if text == "-0" { text = "0" }
        return "\(text) \(p)\(base)"
    }

    /// JavaScript-like toPrecision.
    static func precision(_ v: Double, _ digits: Int) -> String {
        if v == 0 { return String(format: "%.\(max(0, digits - 1))f", 0.0) }
        let mag = Int(floor(log10(abs(v))))
        let decimals = max(0, digits - 1 - mag)
        return String(format: "%.\(decimals)f", v)
    }

    public static func trimmed(_ v: Double) -> String {
        var s = String(format: "%.12g", v)
        if s.contains("e") { return s }
        if s.contains(".") {
            while s.hasSuffix("0") { s.removeLast() }
            if s.hasSuffix(".") { s.removeLast() }
        }
        return s
    }
}
