// SPICE piecewise-linear sources and arbitrary waveforms.
//   toPwl:  capture -> LTspice "PWL file=" text (one "t v" pair per line)
//   fromPwl / fromCsv: a file -> points, resampled for the generator's ARB
//   buffer (0..255 per sample, up to 2048 samples).
import Foundation

public struct PWLPoint: Equatable, Sendable, Codable {
    /// Seconds (or the sample index for a plain list of samples).
    public var t: Double
    /// Volts (or whatever the file holds).
    public var v: Double
    /// From a one-column list: equally spaced, wraps around when resampled.
    public var uniform: Bool

    public init(t: Double, v: Double, uniform: Bool = false) {
        self.t = t
        self.v = v
        self.uniform = uniform
    }
}

public enum PWLError: Error, Equatable, LocalizedError {
    case badPoint(String)
    case backwards
    case tooFewPoints
    case badCsvRow(String)
    case csvBackwards
    case tooFewRows

    public var errorDescription: String? {
        switch self {
        case .badPoint(let near): return "bad PWL point near \"\(near)\""
        case .backwards: return "PWL time must not go backwards"
        case .tooFewPoints: return "PWL needs at least two points"
        case .badCsvRow(let row): return "bad CSV row: \(row)"
        case .csvBackwards: return "CSV time must not go backwards"
        case .tooFewRows: return "CSV needs at least two rows"
        }
    }
}

/// ARB bytes with the source range they were scaled from.
public struct ArbBytes: Equatable, Sendable {
    public var bytes: [UInt8]
    public var min: Double
    public var max: Double
    /// Source swing (max - min), volts for a PWL source.
    public var vpp: Double
}

public enum PWL {
    public static let arbMax = 2048
    public static let arbDefault = 1024

    /// A capture as an LTspice "PWL file=" text; every `decimate`-th sample.
    public static func toPwl(samplesMv: [Double], sampleNs: Double, decimate: Int = 1) -> String {
        let step = max(1, decimate)
        var lines = ["* OpenScope F2C23T capture, \(samplesMv.count) samples, \(JSFormat.number(sampleNs)) ns/sample"]
        for i in stride(from: 0, to: samplesMv.count, by: step) {
            lines.append("\(JSFormat.exponential(Double(i) * sampleNs / 1e9, 6)) \(JSFormat.fixed(samplesMv[i] / 1000, 4))")
        }
        return lines.joined(separator: "\n") + "\n"
    }

    static let spiceScale: [String: Double] = [
        "f": 1e-15, "p": 1e-12, "n": 1e-9, "u": 1e-6, "µ": 1e-6, "m": 1e-3, "k": 1e3, "meg": 1e6, "g": 1e9, "t": 1e12,
    ]

    /// SPICE number: "2.5u", "1m" (milli), "1meg", "10k", "3.3V", "1e-3s".
    /// Case-insensitive like SPICE: "M" is milli, mega is "meg".
    public static func parseSpiceNumber(_ text: String) -> Double? {
        let s = text.trimmingCharacters(in: .whitespacesAndNewlines)
        let re = /([+-]?(?:\d+\.?\d*|\.\d+)(?:e[+-]?\d+)?)(meg|[fpnuµmkgt])?[a-zµΩ°]*/.ignoresCase().asciiOnlyDigits()
        guard let m = s.wholeMatch(of: re) else { return nil }
        var num = String(m.1)
        if num.hasSuffix(".") { num.removeLast() }
        if num.hasPrefix("+") { num.removeFirst() }
        guard let base = Double(num) else { return nil }
        let scale = m.2.map { spiceScale[String($0).lowercased()] ?? 1 } ?? 1
        let v = base * scale
        return v.isFinite ? v : nil
    }

    /// PWL text (a file for "PWL file=", or an inline "PWL(...)" source) ->
    /// points in seconds and volts. Lines starting with "+ " continue the
    /// previous one; a time written as "+1m" is relative to the previous point.
    public static func fromPwl(_ text: String) throws -> [PWLPoint] {
        var joined: [String] = []
        for raw in text.split(omittingEmptySubsequences: false, whereSeparator: { $0 == "\n" || $0 == "\r\n" }) {
            var line = Substring(raw)
            if line.hasSuffix("\r") { line = line.dropLast() }
            if let semi = line.firstIndex(of: ";") { line = line[..<semi] }
            let l = line.trimmingCharacters(in: .whitespacesAndNewlines)
            if l.isEmpty || l.hasPrefix("*") { continue }
            if l.hasPrefix("+"), l.dropFirst().first?.isWhitespace == true, !joined.isEmpty {
                joined[joined.count - 1] += " " + l.dropFirst()
            } else {
                joined.append(l)
            }
        }
        var body = joined.joined(separator: " ")
        if let inline = body.firstMatch(of: /pwl\s*\(([^)]*)\)/.ignoresCase()) { body = String(inline.1) }
        let tokens = body.split(whereSeparator: { $0.isWhitespace || $0 == "," }).map(String.init)
        var points: [PWLPoint] = []
        var last = 0.0
        var k = 0
        while k + 1 < tokens.count {
            let rel = tokens[k].hasPrefix("+")
            let t = parseSpiceNumber(rel ? String(tokens[k].dropFirst()) : tokens[k])
            let v = parseSpiceNumber(tokens[k + 1])
            guard let t, let v else {
                if points.isEmpty {   // a header such as "time voltage": skip one token
                    k += 1
                    continue
                }
                throw PWLError.badPoint("\(tokens[k]) \(tokens[k + 1])")
            }
            let abs = rel ? last + t : t
            if !points.isEmpty && abs < last { throw PWLError.backwards }
            points.append(PWLPoint(t: abs, v: v))
            last = abs
            k += 2
        }
        if points.count < 2 { throw PWLError.tooFewPoints }
        return points
    }

    /// CSV with one column (values, one per sample) or two (time, value).
    /// Header rows are skipped; ";" files may use a decimal comma.
    public static func fromCsv(_ text: String) throws -> [PWLPoint] {
        var rows: [[Double]] = []
        let body = text.hasPrefix(csvBOM) ? String(text.dropFirst()) : text
        for raw in body.split(omittingEmptySubsequences: false, whereSeparator: { $0 == "\n" || $0 == "\r\n" }) {
            let line = raw.trimmingCharacters(in: .whitespacesAndNewlines)
            if line.isEmpty || line.hasPrefix("#") { continue }
            let sep: Character = line.contains(";") ? ";" : (line.contains("\t") ? "\t" : ",")
            let cells = line.split(separator: sep, omittingEmptySubsequences: false)
                .map { $0.trimmingCharacters(in: .whitespaces) }
            let nums = cells.map { c -> Double? in
                guard sep == ";", let comma = c.firstIndex(of: ",") else { return parseSpiceNumber(c) }
                var d = c
                d.replaceSubrange(comma...comma, with: ".")
                return parseSpiceNumber(d)
            }
            let values = nums.compactMap { $0 }
            // a short row after two-column ones would leave the value undefined
            if values.count != nums.count || (rows.first.map { $0.count >= 2 && values.count < 2 } ?? false) {
                if rows.isEmpty { continue }   // header
                throw PWLError.badCsvRow(String(line.prefix(40)))
            }
            rows.append(values)
        }
        if rows.count < 2 { throw PWLError.tooFewRows }
        if rows[0].count >= 2 {
            let points = rows.map { PWLPoint(t: $0[0], v: $0[1]) }
            for k in 1..<points.count where points[k].t < points[k - 1].t { throw PWLError.csvBackwards }
            return points
        }
        return rows.enumerated().map { PWLPoint(t: Double($0.offset), v: $0.element[0], uniform: true) }
    }

    /// One period of `points` sampled at `n` equal steps (2...2048). Uniform
    /// sample lists (one CSV column) wrap from the last value back to the first.
    public static func resample(_ points: [PWLPoint], n: Int = arbDefault) -> [Double] {
        let count = max(2, min(arbMax, n))
        guard let p0 = points.first else { return [] }
        let pts = p0.uniform ? points + [PWLPoint(t: Double(points.count), v: p0.v)] : points
        let t0 = pts[0].t
        let span = pts[pts.count - 1].t - t0
        guard span > 0 else { return [Double](repeating: pts[0].v, count: count) }
        var out = [Double](repeating: 0, count: count)
        var j = 0
        for k in 0..<count {
            let t = t0 + span * Double(k) / Double(count)
            while j < pts.count - 2 && pts[j + 1].t <= t { j += 1 }
            let a = pts[j]
            let b = pts[j + 1]
            let f = b.t > a.t ? (t - a.t) / (b.t - a.t) : 0
            out[k] = a.v + (b.v - a.v) * f
        }
        return out
    }

    /// Values -> ARB bytes, min..max mapped to 0..255 (the output swing is
    /// set with the generator amplitude); a flat input gives 128.
    public static func toArbBytes(_ values: [Double]) -> ArbBytes {
        let lo = values.min() ?? .infinity
        let hi = values.max() ?? -.infinity
        let span = hi - lo
        let bytes = values.map { v -> UInt8 in
            guard span > 0 else { return 128 }
            let x = JSFormat.round((v - lo) / span * 255)
            guard x.isFinite else { return 0 }   // like a Uint8Array store of NaN
            return UInt8(Swift.max(0, Swift.min(255, x)))
        }
        return ArbBytes(bytes: bytes, min: lo, max: hi, vpp: span)
    }

    /// Period of the source points in seconds (for the generator frequency),
    /// or nil for a plain list of samples.
    public static func periodOf(_ points: [PWLPoint]) -> Double? {
        guard let first = points.first, let last = points.last, !first.uniform else { return nil }
        let span = last.t - first.t
        return span > 0 ? span : nil
    }
}
