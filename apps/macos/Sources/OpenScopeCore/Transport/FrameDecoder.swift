// Byte framing of the OpenScope remote protocol (docs/REMOTE.md): text
// replies end with "\n"; binary replies are "#<n><len><bytes>\n".
import Foundation

public enum FrameError: Error, Equatable, LocalizedError {
    /// A text line where a block was expected ("ERR ..." when the meter cannot produce it).
    case textInsteadOfBlock(String)
    case malformedHeader

    public var errorDescription: String? {
        switch self {
        case .textInsteadOfBlock(let line): return line.hasPrefix("ERR") ? String(line.dropFirst(3)).trimmingCharacters(in: .whitespaces) : line
        case .malformedHeader: return "malformed block header"
        }
    }
}

public struct FrameDecoder: Sendable {
    private var buf: [UInt8] = []
    private var start = 0

    public init() {}

    public var count: Int { buf.count - start }
    public var first: UInt8? { start < buf.count ? buf[start] : nil }

    public mutating func push<S: Sequence>(_ bytes: S) where S.Element == UInt8 {
        if start > 4096 && start * 2 > buf.count {
            buf.removeFirst(start)
            start = 0
        }
        buf.append(contentsOf: bytes)
    }

    public mutating func clear() {
        buf.removeAll(keepingCapacity: true)
        start = 0
    }

    /// Next "\n"-terminated line without the terminator (and a trailing "\r"),
    /// or nil if none is complete yet.
    public mutating func takeLine() -> String? {
        guard let nl = buf[start...].firstIndex(of: 0x0A) else { return nil }
        var end = nl
        if end > start && buf[end - 1] == 0x0D { end -= 1 }
        let text = String(decoding: buf[start..<end], as: UTF8.self)
        start = nl + 1
        return text
    }

    /// Next binary block; nil if incomplete. A text line in its place, or a
    /// malformed header, comes back as a failure.
    public mutating func takeBlock() -> Result<Data, FrameError>? {
        guard start < buf.count else { return nil }
        if buf[start] != 0x23 {
            return takeLine().map { .failure(.textInsteadOfBlock($0)) }
        }
        guard count >= 2 else { return nil }
        let n = Int(buf[start + 1]) - 0x30
        guard (1...9).contains(n) else { return malformed() }
        guard count >= 2 + n else { return nil }
        var len = 0
        for i in 0..<n {
            let d = Int(buf[start + 2 + i]) - 0x30
            guard (0...9).contains(d) else { return malformed() }
            len = len * 10 + d
        }
        let dataStart = start + 2 + n
        let end = dataStart + len
        guard buf.count >= end + 1 else { return nil }
        let data = Data(buf[dataStart..<end])
        start = end + (buf[end] == 0x0A ? 1 : 0)
        return .success(data)
    }

    private mutating func malformed() -> Result<Data, FrameError> {
        clear()
        return .failure(.malformedHeader)
    }
}
