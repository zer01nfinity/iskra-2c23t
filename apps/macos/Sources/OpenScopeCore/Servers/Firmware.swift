// Firmware images for the meter: sanity checks before flashing, and the
// macOS hand-over to scripts/flash_macos.py in Terminal (the raw write needs
// sudo, which the user approves there with Touch ID or the password).
import Foundation

public enum FirmwareError: Error, Equatable, LocalizedError {
    case tooSmall
    case tooLarge(Int)
    case badStackPointer
    case notThumb
    case resetOutsideApp
    case flasherMissing
    case launchFailed(String)

    public var errorDescription: String? {
        switch self {
        case .tooSmall: return "file too small for a firmware image"
        case .tooLarge(let kb): return "larger than \(kb) KB"
        case .badStackPointer: return "no valid stack pointer: not an F2C23T app image"
        case .notThumb: return "reset vector is not Thumb code"
        case .resetOutsideApp: return "reset vector outside the application area"
        case .flasherMissing: return "scripts/flash_macos.py not found"
        case .launchFailed(let s): return s
        }
    }
}

/// What `FirmwareImage.inspect` found in an application image.
public struct FirmwareInfo: Equatable, Sendable {
    public var size: Int
    /// Initial stack pointer (vector table word 0).
    public var stackPointer: UInt32
    /// Reset handler address (vector table word 1, Thumb bit set).
    public var resetVector: UInt32
    /// Flash address the image was linked for.
    public var base: UInt32
    /// "HW4.0" or "LT / older".
    public var hw: String
    /// "v2026.10.1-u10", or empty when the image carries no version string.
    public var version: String
}

public enum FirmwareImage {
    static let ramStart: UInt32 = 0x2000_0000
    static let ramEnd: UInt32 = 0x2003_6078
    static let bases: [(base: UInt32, hw: String)] = [(0x0800_7000, "HW4.0"), (0x0800_8000, "LT / older")]
    /// Largest application image.
    public static let maxSize = 224 * 1024

    /// Checks that `data` is an application image for the meter and tells
    /// which hardware it was linked for.
    public static func inspect(_ data: Data) throws -> FirmwareInfo {
        let bytes = [UInt8](data)
        guard bytes.count >= 1024 else { throw FirmwareError.tooSmall }
        guard bytes.count <= maxSize else { throw FirmwareError.tooLarge(maxSize / 1024) }
        func word(_ at: Int) -> UInt32 {
            UInt32(bytes[at]) | UInt32(bytes[at + 1]) << 8 | UInt32(bytes[at + 2]) << 16 | UInt32(bytes[at + 3]) << 24
        }
        let sp = word(0)
        let reset = word(4)
        guard sp >= ramStart, sp <= ramEnd, sp % 4 == 0 else { throw FirmwareError.badStackPointer }
        guard reset & 1 == 1 else { throw FirmwareError.notThumb }
        // The reset handler follows the vector table, so the highest base below
        // it is the one the image was linked for.
        let target = bases
            .filter { reset > $0.base && UInt64(reset) < UInt64($0.base) + UInt64(maxSize) }
            .max { $0.base < $1.base }
        guard let target else { throw FirmwareError.resetOutsideApp }
        return FirmwareInfo(size: bytes.count, stackPointer: sp, resetVector: reset, base: target.base,
                            hw: target.hw, version: findVersion(bytes))
    }

    /// The first `v<4 digits>.<digits>.<digits>[-u<digits>]` in the image.
    static func findVersion(_ b: [UInt8]) -> String {
        func isDigit(_ i: Int) -> Bool { i < b.count && b[i] >= 0x30 && b[i] <= 0x39 }
        func digits(_ i: Int) -> Int {   // index after a run of digits
            var j = i
            while isDigit(j) { j += 1 }
            return j
        }
        var i = 0
        while i < b.count {
            defer { i += 1 }
            guard b[i] == UInt8(ascii: "v") else { continue }
            var j = i + 1
            guard digits(j) - j >= 4 else { continue }
            j += 4
            guard j < b.count, b[j] == UInt8(ascii: ".") else { continue }
            let minorEnd = digits(j + 1)
            guard minorEnd > j + 1, minorEnd < b.count, b[minorEnd] == UInt8(ascii: ".") else { continue }
            var end = digits(minorEnd + 1)
            guard end > minorEnd + 1 else { continue }
            if end + 2 < b.count, b[end] == UInt8(ascii: "-"), b[end + 1] == UInt8(ascii: "u") {
                let uEnd = digits(end + 2)
                if uEnd > end + 2 { end = uEnd }
            }
            return String(decoding: b[i..<end], as: UTF8.self)
        }
        return ""
    }
}

/// Hands a firmware image to scripts/flash_macos.py in a Terminal window.
public struct FlashLauncher: Sendable {
    /// The repository root (holds scripts/flash_macos.py).
    public var repoRoot: URL
    /// Opens the written .command file; the default runs `/usr/bin/open -a Terminal`.
    public var opener: @Sendable (URL) throws -> Void

    public init(repoRoot: URL, opener: @escaping @Sendable (URL) throws -> Void = { try FlashLauncher.openInTerminal($0) }) {
        self.repoRoot = repoRoot
        self.opener = opener
    }

    /// POSIX single-quote quoting: `it's` -> `'it'\''s'`.
    public static func shellQuote(_ s: String) -> String {
        "'" + s.replacingOccurrences(of: "'", with: "'\\''") + "'"
    }

    /// The zsh script Terminal runs.
    public static func script(repoRoot: String, imagePath: String) -> String {
        [
            "#!/bin/zsh",
            "cd \(shellQuote(repoRoot)) || exit 1",
            "python3 scripts/flash_macos.py --wait 600 \(shellQuote(imagePath))",
            "echo",
            "read -k1 \"?Press any key to close…\"",
            "",
        ].joined(separator: "\n")
    }

    /// Writes `flash.command` (mode 0700) into a new temporary directory, opens
    /// it and returns its URL.
    @discardableResult
    public func launch(image: URL) throws -> URL {
        let flasher = repoRoot.appendingPathComponent("scripts/flash_macos.py")
        guard FileManager.default.fileExists(atPath: flasher.path) else { throw FirmwareError.flasherMissing }
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("openscope-\(UUID().uuidString.prefix(8))", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true,
                                                attributes: [.posixPermissions: 0o700])
        let file = dir.appendingPathComponent("flash.command")
        let text = FlashLauncher.script(repoRoot: repoRoot.path, imagePath: image.path)
        guard FileManager.default.createFile(atPath: file.path, contents: Data(text.utf8),
                                             attributes: [.posixPermissions: 0o700]) else {
            throw FirmwareError.launchFailed("cannot write \(file.path)")
        }
        try opener(file)
        return file
    }

    /// `/usr/bin/open -a Terminal <file>`.
    public static func openInTerminal(_ file: URL) throws {
        let p = Process()
        p.executableURL = URL(fileURLWithPath: "/usr/bin/open")
        p.arguments = ["-a", "Terminal", file.path]
        do {
            try p.run()
        } catch {
            throw FirmwareError.launchFailed(errorText(error))
        }
        p.waitUntilExit()
        if p.terminationStatus != 0 { throw FirmwareError.launchFailed("open exited with \(p.terminationStatus)") }
    }
}
