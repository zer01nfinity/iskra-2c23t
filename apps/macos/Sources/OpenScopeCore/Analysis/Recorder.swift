// Recording of samples and CSV export.
import Foundation

public struct Recorder: Equatable, Sendable {
    public let limit: Int
    public private(set) var rows: [MeterSample] = []
    /// ms
    public private(set) var start: Double = 0
    public private(set) var active = false
    /// Marker text waiting for the next sample.
    public private(set) var pendingNote = ""
    public private(set) var marks = 0

    public init(limit: Int = 2_000_000) {
        self.limit = Swift.max(1, limit)
    }

    public var count: Int { rows.count }

    /// Starts or pauses recording; a new recording starts its clock at `now` (ms).
    public mutating func toggle(now: Double) {
        active.toggle()
        if active && rows.isEmpty { start = now }
    }

    public mutating func add(_ sample: MeterSample?) {
        guard active, var sample else { return }
        if rows.count >= limit { rows.removeFirst() }
        if !pendingNote.isEmpty { sample.note = pendingNote }
        rows.append(sample)
        pendingNote = ""
    }

    /// A marker: the text goes into the "note" column of the next sample.
    @discardableResult
    public mutating func mark(_ text: String) -> Bool {
        guard active else { return false }
        pendingNote = pendingNote.isEmpty ? text : "\(pendingNote); \(text)"
        marks += 1
        return true
    }

    public mutating func clear(now: Double) {
        rows = []
        start = now
        pendingNote = ""
        marks = 0
    }

    /// Whole seconds from the start to the last sample.
    public func durationS() -> Int {
        guard let last = rows.last else { return 0 }
        return Int(JSFormat.round((last.t - start) / 1000))
    }

    public var csv: String { Self.csv(rows, start: start) }

    static func field(_ s: String) -> String {
        s.contains(where: { $0 == "\"" || $0 == "," || $0 == "\n" || $0 == "\r" || $0 == "\r\n" })
            ? "\"" + s.replacingOccurrences(of: "\"", with: "\"\"") + "\"" : s
    }

    /// UTF-8 with a BOM so spreadsheet apps show "Ω", "µ" and "°C" correctly.
    /// time,elapsed_s,value,unit,value_si,unit_si,mode,relative,note
    public static func csv(_ rows: [MeterSample], start: Double) -> String {
        var lines = ["time,elapsed_s,value,unit,value_si,unit_si,mode,relative,note"]
        lines.reserveCapacity(rows.count + 1)
        for r in rows {
            lines.append([
                JSFormat.isoTimestamp(ms: r.t),
                JSFormat.fixed((r.t - start) / 1000, 3),
                r.raw,
                r.unit,
                JSFormat.precision(r.v, 7),
                r.base,
                r.mode,
                r.rel ? "1" : "0",
                r.note ?? "",
            ].map(field).joined(separator: ","))
        }
        return csvBOM + lines.joined(separator: "\n") + "\n"
    }

    /// File name stamp: "2026-10-28-12-34-56" (UTC).
    public static func fileStamp(_ date: Date = Date()) -> String {
        String(JSFormat.isoTimestamp(date).prefix(19)).replacingOccurrences(of: ":", with: "-")
            .replacingOccurrences(of: "T", with: "-")
    }
}
