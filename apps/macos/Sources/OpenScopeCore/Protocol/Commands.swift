// Command builders. The firmware takes one command per line of at most 95
// bytes; anything else would desynchronise replies.
import Foundation

public enum CommandError: Error, Equatable, LocalizedError {
    case empty, multiline, tooLong, badArb(String)

    public var errorDescription: String? {
        switch self {
        case .empty: return "empty command"
        case .multiline: return "command must be a single line"
        case .tooLong: return "command longer than 95 bytes"
        case .badArb(let s): return s
        }
    }
}

public enum Cmd {
    public static let maxLine = 95
    /// Up to 40 samples per ARB:DATA line (80 hex digits: 89 bytes with the name).
    public static let arbChunk = 40

    public static func check(_ text: String) throws -> String {
        if text.trimmingCharacters(in: .whitespaces).isEmpty { throw CommandError.empty }
        if text.contains("\n") || text.contains("\r") { throw CommandError.multiline }
        if text.utf8.count > maxLine { throw CommandError.tooLong }
        return text
    }

    static func onOff(_ on: Bool) -> String { on ? "ON" : "OFF" }

    public static let idn = "*IDN?"
    public static let screen = "SCREEN?"
    public static func setScreen(_ name: String) -> String { "SCREEN \(name)" }
    public static let measAll = "MEAS:ALL?"
    public static let meas = "MEAS?"
    public static let stats = "MEAS:STAT?"
    public static let statsReset = "MEAS:STAT:RESET"
    public static let mode = "MEAS:MODE?"
    public static func setMode(_ mode: String) -> String { "MEAS:MODE \(mode)" }
    /// HOLD | REL | LOCK
    public static func flag(_ name: String, _ on: Bool) -> String { "MEAS:\(name) \(onOff(on))" }
    public static let gen = "GEN?"
    public static let sys = "SYS?"
    public static let screenshot = "SCREENSHOT?"
    public static let screenshotRle = "SCREENSHOT:RLE?"
    public static let wave = "WAVE?"
    public static let bode = "BODE?"
    public static func key(_ name: String, long: Bool = false) -> String { long ? "KEY \(name) LONG" : "KEY \(name)" }
    public static let bootloader = "BOOTLOADER CONFIRM"
    public static func stream(_ on: Bool) -> String { "MEAS:STREAM \(onOff(on))" }
    public static let log = "LOG?"
    public static func logStart(_ seconds: Int) -> String { "LOG:START \(max(1, seconds))" }
    public static let logStop = "LOG:STOP"
    public static func genWave(_ name: String) -> String { "GEN:WAVE \(name)" }
    public static func genFreq(_ hz: Double) -> String { "GEN:FREQ \(Int(hz.rounded()))" }
    public static func genDuty(_ pct: Double) -> String { "GEN:DUTY \(Int(pct.rounded()))" }
    public static func genAmp(_ volts: Double) -> String { "GEN:AMP \(String(format: "%.1f", volts))" }
    public static func genOut(_ on: Bool) -> String { "GEN:OUT \(onOff(on))" }
    public static func scopeRun(_ run: Bool) -> String { run ? "SCOPE:RUN" : "SCOPE:STOP" }
    public static let scopeRunQuery = "SCOPE:RUN?"
    public static let arb = "ARB?"
    public static func arbLoad(_ n: Int) -> String { "ARB:LOAD \(n)" }
    public static let arbEnd = "ARB:END"
    public static let arbSave = "ARB:SAVE"
    public static func tolerance(_ value: String) -> String { "MEAS:TOL \(value)" }
    public static let toleranceQuery = "MEAS:TOL?"
    public static let eseries = "MEAS:ESERIES?"
    public static let breaks = "MEAS:BREAKS?"

    public static func arbData(_ bytes: ArraySlice<UInt8>) throws -> String {
        guard bytes.count <= arbChunk else { throw CommandError.badArb("at most 40 samples per ARB:DATA") }
        return "ARB:DATA " + bytes.map { String(format: "%02X", $0) }.joined()
    }

    /// The whole upload of an arbitrary waveform (firmware u9).
    public static func arbUpload(_ bytes: [UInt8]) throws -> [String] {
        guard (2...2048).contains(bytes.count) else { throw CommandError.badArb("ARB needs 2..2048 samples") }
        var out = [arbLoad(bytes.count)]
        var k = 0
        while k < bytes.count {
            out.append(try arbData(bytes[k..<min(k + arbChunk, bytes.count)]))
            k += arbChunk
        }
        out.append(arbEnd)
        return out
    }

    public static let waves = ["SINE", "SQUARE", "SAW", "HALF", "FULL", "STEPUP", "STEPDN", "EXPUP", "EXPDN", "DC",
                               "MULTI", "SINK", "LORENTZ", "TRI", "NOISE", "ARB"]
    public static let keys = ["MENU", "OK", "UP", "DOWN", "LEFT", "RIGHT", "F1", "F2", "F3", "F4", "AUTO", "SAVE",
                              "CH1", "CH2"]
    /// Keys with a long-press function (src/remote.c).
    public static let longKeys: Set<String> = ["F1", "F2", "F3", "F4", "AUTO", "SAVE", "CH1"]
}

/// Anything that can run protocol commands: the live session, the demo meter,
/// a test double. Replies are single lines; blocks come back as bytes.
public protocol CommandRunner: AnyObject, Sendable {
    func command(_ text: String) async throws -> String
    func block(_ text: String) async throws -> Data
}

public enum MeterError: Error, Equatable, LocalizedError {
    case notConnected
    case device(String)       // "ERR ..." reply, without the prefix
    case timeout
    case protocolError(String)

    public var errorDescription: String? {
        switch self {
        case .notConnected: return "not connected"
        case .device(let s): return s
        case .timeout: return "timeout"
        case .protocolError(let s): return s
        }
    }
}
