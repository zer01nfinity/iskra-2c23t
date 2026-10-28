// Number and time formatting that matches the desktop app's JavaScript output
// byte for byte (CSV exports, PWL files, labels), so files written by either
// app look the same.
import Foundation

enum JSFormat {
    /// Math.round: halves go up (towards +infinity).
    static func round(_ x: Double) -> Double { (x + 0.5).rounded(.down) }

    /// True when `v` lies exactly halfway between two `digits`-digit results
    /// of printf style "f" or "e" (printf then rounds to even, JS away from zero).
    static func isTie(_ v: Double, digits: Int, style: String) -> Bool {
        let s = String(format: "%.\(digits + 25)\(style)", abs(v))
        let mantissa = s.split(separator: "e").first ?? Substring(s)
        guard let dot = mantissa.firstIndex(of: ".") else { return false }
        let tail = mantissa[mantissa.index(after: dot)...].dropFirst(digits)
        return tail.first == "5" && tail.dropFirst().allSatisfy { $0 == "0" }
    }

    /// `v` moved off an exact tie, away from zero, so printf rounds like JS.
    static func untied(_ v: Double, digits: Int, style: String) -> Double {
        guard v != 0, isTie(v, digits: digits, style: style) else { return v }
        return v > 0 ? v.nextUp : v.nextDown
    }

    /// Number.prototype.toFixed (ties away from zero; -0 prints as "0").
    static func fixed(_ v: Double, _ digits: Int) -> String {
        guard v.isFinite else { return v.isNaN ? "NaN" : (v > 0 ? "Infinity" : "-Infinity") }
        let d = max(0, digits)
        return String(format: "%.\(d)f", v == 0 ? 0 : untied(v, digits: d, style: "f"))
    }

    /// Number.prototype.toExponential: "2.000000e-8", "1.2345e+4".
    static func exponential(_ v: Double, _ digits: Int) -> String {
        guard v.isFinite else { return v.isNaN ? "NaN" : (v > 0 ? "Infinity" : "-Infinity") }
        let d = max(0, digits)
        let s = String(format: "%.\(d)e", v == 0 ? 0 : untied(v, digits: d, style: "e"))
        guard let e = s.firstIndex(where: { $0 == "e" || $0 == "E" }) else { return s }
        let mantissa = s[..<e]
        let exp = Int(s[s.index(after: e)...]) ?? 0
        return "\(mantissa)e\(exp < 0 ? "-" : "+")\(abs(exp))"
    }

    /// Number.prototype.toPrecision: fixed notation unless the exponent is
    /// below -6 or at least `digits`.
    static func precision(_ v: Double, _ digits: Int) -> String {
        guard v.isFinite else { return v.isNaN ? "NaN" : (v > 0 ? "Infinity" : "-Infinity") }
        let p = max(1, digits)
        if v == 0 { return p > 1 ? "0." + String(repeating: "0", count: p - 1) : "0" }
        let v = untied(v, digits: p - 1, style: "e")
        let s = String(format: "%.\(p - 1)e", v)
        guard let e = s.firstIndex(of: "e"), let exp = Int(s[s.index(after: e)...]) else { return s }
        if exp < -6 || exp >= p { return exponential(v, p - 1) }
        return String(format: "%.\(max(0, p - 1 - exp))f", v)
    }

    /// String(number) for the values the app prints (no exponent below 1e21).
    static func number(_ v: Double) -> String {
        guard v.isFinite else { return v.isNaN ? "NaN" : (v > 0 ? "Infinity" : "-Infinity") }
        if v == v.rounded(), abs(v) < 1e15 { return String(Int64(v)) }
        return "\(v)"
    }

    /// Date.prototype.toISOString for a time in milliseconds since 1970:
    /// "2026-10-28T12:34:56.789Z" (UTC).
    static func isoTimestamp(ms: Double) -> String {
        guard ms.isFinite else { return "Invalid Date" }
        let total = Int64((ms).rounded(.down))
        var days = total / 86_400_000
        var rem = total % 86_400_000
        if rem < 0 {
            rem += 86_400_000
            days -= 1
        }
        // days -> civil date (Howard Hinnant's algorithm)
        let z = days + 719_468
        let era = (z >= 0 ? z : z - 146_096) / 146_097
        let doe = z - era * 146_097
        let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146_096) / 365
        let doy = doe - (365 * yoe + yoe / 4 - yoe / 100)
        let mp = (5 * doy + 2) / 153
        let d = doy - (153 * mp + 2) / 5 + 1
        let m = mp < 10 ? mp + 3 : mp - 9
        let y = yoe + era * 400 + (m <= 2 ? 1 : 0)
        let h = rem / 3_600_000
        let mi = (rem / 60000) % 60
        let s = (rem / 1000) % 60
        let msPart = rem % 1000
        return String(format: "%04lld-%02lld-%02lldT%02lld:%02lld:%02lld.%03lldZ", y, m, d, h, mi, s, msPart)
    }

    static func isoTimestamp(_ date: Date) -> String { isoTimestamp(ms: date.timeIntervalSince1970 * 1000) }
}

/// CSV text starts with this byte order mark so spreadsheet apps read UTF-8.
let csvBOM = "\u{FEFF}"
