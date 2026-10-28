// Reference waveforms (REF A / REF B): copies of a capture drawn dimmed
// under the live trace, exportable as JSON ("openscope-ref" version 1, the
// same file the desktop app writes and reads).
import Foundation

public enum RefSlot: String, Sendable, Codable, CaseIterable, Comparable {
    case A, B

    public static func < (a: RefSlot, b: RefSlot) -> Bool { a.rawValue < b.rawValue }
}

public struct RefWaveform: Equatable, Sendable, Codable {
    public var ch1: [Double]
    public var ch2: [Double]
    public var sampleNs: Double
    public var vdivMv: [Double]
    public var label: String

    public init(ch1: [Double], ch2: [Double], sampleNs: Double, vdivMv: [Double] = [0, 0], label: String) {
        self.ch1 = ch1
        self.ch2 = ch2
        self.sampleNs = sampleNs
        self.vdivMv = vdivMv
        self.label = label
    }
}

public enum RefError: Error, Equatable, LocalizedError {
    case notReferenceFile
    case badReference(RefSlot)

    public var errorDescription: String? {
        switch self {
        case .notReferenceFile: return "not an OpenScope reference file"
        case .badReference(let s): return "bad reference \(s.rawValue)"
        }
    }
}

public struct RefStore: Equatable, Sendable {
    public static let format = "openscope-ref"

    public var slots: [RefSlot: RefWaveform] = [:]
    public var visible = true

    public init() {}

    public subscript(slot: RefSlot) -> RefWaveform? {
        get { slots[slot] }
        set { slots[slot] = newValue }
    }

    /// Stores a copy of a capture; the label defaults to the UTC time "HH:MM:SS".
    public mutating func save(_ slot: RefSlot, wave: WaveCapture, label: String = "", now: Date = Date()) {
        let stamp = JSFormat.isoTimestamp(now)
        let start = stamp.index(stamp.startIndex, offsetBy: 11)
        let end = stamp.index(start, offsetBy: 8)
        let vdiv = wave.vdivMv.isEmpty ? [0, 0] : wave.vdivMv
        slots[slot] = RefWaveform(ch1: wave.ch1, ch2: wave.ch2, sampleNs: wave.sampleNs, vdivMv: vdiv,
                                  label: label.isEmpty ? String(stamp[start..<end]) : label)
    }

    /// Clears one slot, or both when `slot` is nil.
    public mutating func clear(_ slot: RefSlot? = nil) {
        if let slot { slots[slot] = nil } else { slots = [:] }
    }

    public var any: Bool { !slots.isEmpty }

    // MARK: JSON

    struct File: Codable {
        var format: String
        var version: Int
        var refs: [String: RefWaveform]
    }

    /// The export file: {"format":"openscope-ref","version":1,"refs":{"A":{...}}}
    public func jsonData() throws -> Data {
        var refs: [String: RefWaveform] = [:]
        for (k, v) in slots { refs[k.rawValue] = v }
        let enc = JSONEncoder()
        enc.outputFormatting = [.sortedKeys]
        return try enc.encode(File(format: Self.format, version: 1, refs: refs))
    }

    public func jsonString() throws -> String { String(decoding: try jsonData(), as: UTF8.self) }

    /// Lenient view of an imported file, so a bad slot can be named.
    struct ImportFile: Decodable {
        var format: String?
        var refs: [String: Entry]?

        enum CodingKeys: String, CodingKey { case format, refs }

        init(from decoder: Decoder) throws {
            let c = try decoder.container(keyedBy: CodingKeys.self)
            format = try? c.decode(String.self, forKey: .format)
            refs = try? c.decode([String: Entry].self, forKey: .refs)
        }
    }

    struct Entry: Decodable {
        var isNull = false
        var ch1: [Double]?
        var ch2: [Double]?
        var sampleNs: Double?
        var vdivMv: [Double]?
        var label: String?

        enum CodingKeys: String, CodingKey { case ch1, ch2, sampleNs, vdivMv, label }

        init(from decoder: Decoder) throws {
            if let single = try? decoder.singleValueContainer(), single.decodeNil() {
                isNull = true
                return
            }
            guard let c = try? decoder.container(keyedBy: CodingKeys.self) else { return }
            ch1 = try? c.decode([Double].self, forKey: .ch1)
            ch2 = try? c.decode([Double].self, forKey: .ch2)
            sampleNs = try? c.decode(Double.self, forKey: .sampleNs)
            vdivMv = try? c.decode([Double].self, forKey: .vdivMv)
            if let l = try? c.decode(String.self, forKey: .label) {
                label = l
            } else if let l = try? c.decode(Double.self, forKey: .label), l != 0 {
                label = JSFormat.number(l)
            }
        }
    }

    /// Loads refs from exported JSON; returns the slots loaded. Throws
    /// `RefError` for another file or a malformed reference (slots loaded
    /// before the bad one stay loaded, like the JS version).
    @discardableResult
    public mutating func load(json data: Data) throws -> [RefSlot] {
        guard let file = try? JSONDecoder().decode(ImportFile.self, from: data),
              file.format == Self.format, let refs = file.refs
        else { throw RefError.notReferenceFile }
        var loaded: [RefSlot] = []
        for s in RefSlot.allCases {
            guard let r = refs[s.rawValue], !r.isNull else { continue }
            guard let ch1 = r.ch1, let ch2 = r.ch2, ch1.count > 1, ch1.count <= 65536, ch1.count == ch2.count,
                  let sampleNs = r.sampleNs, sampleNs.isFinite, sampleNs > 0
            else { throw RefError.badReference(s) }
            let label = r.label.flatMap { $0.isEmpty ? nil : $0 } ?? s.rawValue
            slots[s] = RefWaveform(ch1: ch1, ch2: ch2, sampleNs: sampleNs,
                                   vdivMv: r.vdivMv.map { Array($0.prefix(2)) } ?? [0, 0],
                                   label: String(label.prefix(40)))
            loaded.append(s)
        }
        return loaded
    }

    @discardableResult
    public mutating func load(json text: String) throws -> [RefSlot] {
        try load(json: Data(text.utf8))
    }
}
