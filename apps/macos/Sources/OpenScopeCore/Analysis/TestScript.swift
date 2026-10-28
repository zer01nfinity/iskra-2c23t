// Test scripts: a few lines of text that drive the meter and check readings,
// e.g. a production test of a power supply board.
//
//   # 5 V rail
//   mode DCV
//   wait 1s
//   expect 4.9..5.1 V
//   expect 5 ±2% V within 3s
//   gen freq 1k
//   gen out on
//   key F1 long
//   send SCOPE:RUN
//   note "board 17"
//
// TestScript.parse() is pure; TestScript.run() talks to the meter through a
// `ScriptContext` (a CommandRunner plus an injectable reading source and clock).
import Foundation

public struct ScriptStep: Equatable, Sendable {
    public enum Action: Equatable, Sendable {
        /// A protocol command (mode, screen, gen, key, send).
        case command(String)
        case wait(ms: Double)
        /// A reading between `lo` and `hi` (base units), of `base` when set.
        case expectRange(lo: Double, hi: Double, base: String?, withinMs: Double)
        /// A reading whose text is exactly this ("OPEN").
        case expectText(String, withinMs: Double)
        case note(String)
    }

    /// 1-based line in the script.
    public var line: Int
    /// The line without its comment.
    public var src: String
    /// mode, screen, gen, key, send, wait, expect, note
    public var op: String
    public var action: Action

    public init(line: Int, src: String, op: String, action: Action) {
        self.line = line
        self.src = src
        self.op = op
        self.action = action
    }

    public var command: String? {
        if case .command(let c) = action { return c }
        return nil
    }

    public var ms: Double? {
        if case .wait(let ms) = action { return ms }
        return nil
    }

    public var lo: Double? {
        if case .expectRange(let lo, _, _, _) = action { return lo }
        return nil
    }

    public var hi: Double? {
        if case .expectRange(_, let hi, _, _) = action { return hi }
        return nil
    }

    public var base: String? {
        if case .expectRange(_, _, let base, _) = action { return base }
        return nil
    }

    public var within: Double? {
        switch action {
        case .expectRange(_, _, _, let w), .expectText(_, let w): return w
        default: return nil
        }
    }

    /// The expected text, or the note.
    public var text: String? {
        switch action {
        case .expectText(let t, _), .note(let t): return t
        default: return nil
        }
    }
}

public struct ScriptIssue: Equatable, Sendable {
    public var line: Int
    public var msg: String
}

public struct ParsedScript: Equatable, Sendable {
    public var steps: [ScriptStep]
    public var errors: [ScriptIssue]
}

/// A reading as the script sees it.
public struct ScriptReading: Equatable, Sendable {
    /// Text as shown ("5.002", "OPEN").
    public var value: String
    /// Base units, nil for text.
    public var v: Double?
    public var base: String

    public init(value: String, v: Double?, base: String) {
        self.value = value
        self.v = v
        self.base = base
    }

    public init(_ r: MeterReading) {
        self.init(value: r.value, v: r.baseValue, base: r.baseUnit)
    }
}

/// What the runner needs: the meter for commands, where readings come from,
/// a clock (ms) and an abort flag. Tests inject all of them.
public struct ScriptContext: Sendable {
    public var runner: any CommandRunner
    /// The next reading, waiting at most `timeoutMs`; nil when none came.
    public var nextReading: @Sendable (_ timeoutMs: Double) async -> ScriptReading?
    public var sleep: @Sendable (_ ms: Double) async throws -> Void
    /// Milliseconds on any monotonic clock.
    public var now: @Sendable () -> Double
    public var aborted: @Sendable () -> Bool

    public init(runner: any CommandRunner,
                nextReading: @escaping @Sendable (_ timeoutMs: Double) async -> ScriptReading?,
                sleep: @escaping @Sendable (_ ms: Double) async throws -> Void = { ms in
                    try? await Task.sleep(nanoseconds: UInt64(max(0, min(ms, 1e9)) * 1e6))
                },
                now: @escaping @Sendable () -> Double = { Date().timeIntervalSince1970 * 1000 },
                aborted: @escaping @Sendable () -> Bool = { Task.isCancelled }) {
        self.runner = runner
        self.nextReading = nextReading
        self.sleep = sleep
        self.now = now
        self.aborted = aborted
    }
}

public struct ScriptStepResult: Equatable, Sendable {
    public enum Status: String, Sendable { case done, pass, fail, error, skipped }

    public var line: Int
    public var src: String
    public var status: Status
    /// Reply, "got (wanted)", the note or the error text.
    public var detail: String
    /// The last reading of an expect step, base units.
    public var measured: Double?

    public init(line: Int, src: String, status: Status, detail: String = "", measured: Double? = nil) {
        self.line = line
        self.src = src
        self.status = status
        self.detail = detail
        self.measured = measured
    }
}

public struct ScriptRun: Equatable, Sendable {
    public var passed: Int
    public var failed: Int
    public var results: [ScriptStepResult]
}

public enum TestScript {
    static let modes = ["AUTO", "DCV", "ACV", "RES", "DIODE", "CAP", "LIVE", "TEMP", "AC10A", "DC10A", "ACMA", "DCMA"]
    static let screens = ["DMM", "SCOPE", "GEN", "MENU", "SETTINGS"]

    /// unit text -> (base unit, factor)
    static let units: [String: (base: String, factor: Double)] = [
        "V": ("V", 1), "MV": ("V", 1e-3), "UV": ("V", 1e-6),
        "A": ("A", 1), "MA": ("A", 1e-3), "UA": ("A", 1e-6), "µA": ("A", 1e-6),
        "Ω": ("Ω", 1), "OHM": ("Ω", 1), "R": ("Ω", 1), "KΩ": ("Ω", 1e3), "KOHM": ("Ω", 1e3), "MΩ": ("Ω", 1e6),
        "MOHM": ("Ω", 1e6),
        "F": ("F", 1), "MF": ("F", 1e-3), "UF": ("F", 1e-6), "µF": ("F", 1e-6), "NF": ("F", 1e-9), "PF": ("F", 1e-12),
        "C": ("°C", 1), "°C": ("°C", 1),
    ]

    /// "1s", "250ms", "2m", "500" (ms) -> milliseconds.
    public static func parseDuration(_ text: String?) -> Double? {
        guard let text, let m = text.wholeMatch(of: /(\d+(?:\.\d+)?)(ms|s|m)?/.ignoresCase().asciiOnlyDigits()),
              let v = Double(m.1) else { return nil }
        let unit = m.2.map { $0.lowercased() } ?? "ms"
        let k: Double = unit == "s" ? 1000 : (unit == "m" ? 60000 : 1)
        return v * k
    }

    static func unitOf(_ token: String) -> (base: String, factor: Double)? {
        units[token.uppercased()] ?? units[token]
    }

    enum Expectation {
        case range(lo: Double, hi: Double, base: String?, within: Double)
        case text(String, within: Double)
        case error(String)
    }

    /// "4.9..5.1", "5±2%", "5 ±0.1", "10k ±1%" (with the unit token after)
    static func parseExpect(_ args: [String]) -> Expectation {
        var rest = args.joined(separator: " ")
        var within = 3000.0
        if let w = rest.firstMatch(of: /\s+within\s+(\S+)\s*$/.ignoresCase()) {
            guard let d = parseDuration(String(w.1)) else { return .error("bad duration \"\(w.1)\"") }
            within = d
            rest = String(rest[..<w.range.lowerBound])
        }
        rest = rest.trimmingCharacters(in: .whitespacesAndNewlines)
        if rest.wholeMatch(of: /"[^"]*"|[A-Z]+/) != nil && units[rest.uppercased()] == nil {
            return .text(rest.replacingOccurrences(of: "\"", with: ""), within: within)   // e.g. expect OPEN
        }
        var tokens = rest.split(whereSeparator: \.isWhitespace).map(String.init)
        if tokens.isEmpty { tokens = [""] }
        var unit: (base: String, factor: Double)?
        if tokens.count > 1, let last = tokens.last {
            guard let u = unitOf(last) else { return .error("unknown unit \"\(last)\"") }
            unit = u
            tokens.removeLast()
        }
        let expr = tokens.joined()
        let factor = unit?.factor ?? 1
        let lo: Double?
        let hi: Double?
        if let m = expr.wholeMatch(of: /(.+?)\.\.(.+)/) {
            lo = Units.parseSi(String(m.1))
            hi = Units.parseSi(String(m.2))
        } else if let m = expr.wholeMatch(of: /(.+?)±(.+?)(%?)/) ?? expr.wholeMatch(of: /(.+?)\+-(.+?)(%?)/) {
            guard let nom = Units.parseSi(String(m.1)), let tol = Units.parseSi(String(m.2)) else {
                return .error("bad limits \"\(expr)\"")
            }
            let d = m.3.isEmpty ? tol : abs(nom) * tol / 100
            lo = nom - d
            hi = nom + d
        } else {
            return .error("expected \"lo..hi\" or \"nominal ±tol[%]\", got \"\(expr)\"")
        }
        guard let lo, let hi, lo <= hi else { return .error("bad limits \"\(expr)\"") }
        return .range(lo: lo * factor, hi: hi * factor, base: unit?.base, within: within)
    }

    /// Steps and per-line errors of a script.
    public static func parse(_ text: String) -> ParsedScript {
        var steps: [ScriptStep] = []
        var errors: [ScriptIssue] = []
        let lines = text.split(omittingEmptySubsequences: false, whereSeparator: { $0 == "\n" || $0 == "\r\n" })
        for (idx, rawLine) in lines.enumerated() {
            let line = idx + 1
            var raw = Substring(rawLine)
            if let c = raw.firstMatch(of: /\s+#.*$/) { raw = raw[..<c.range.lowerBound] }
            let src = raw.trimmingCharacters(in: .whitespacesAndNewlines)
            if src.isEmpty || src.hasPrefix("#") { continue }
            let parts = src.split(whereSeparator: \.isWhitespace).map(String.init)
            guard let word = parts.first else { continue }
            let args = Array(parts.dropFirst())
            let op = word.lowercased()
            func arg(_ k: Int) -> String { k < args.count ? args[k] : "" }
            func fail(_ msg: String) { errors.append(ScriptIssue(line: line, msg: msg)) }
            func add(_ action: ScriptStep.Action) { steps.append(ScriptStep(line: line, src: src, op: op, action: action)) }
            switch op {
            case "mode":
                let m = arg(0).uppercased()
                if modes.contains(m) { add(.command("MEAS:MODE \(m)")) } else { fail("unknown mode \"\(arg(0))\"") }
            case "screen":
                let s = arg(0).uppercased()
                if screens.contains(s) { add(.command("SCREEN \(s)")) } else { fail("unknown screen \"\(arg(0))\"") }
            case "gen":
                let what = arg(0).lowercased()
                let val = arg(1)
                if what == "wave" && Cmd.waves.contains(val.uppercased()) {
                    add(.command("GEN:WAVE \(val.uppercased())"))
                } else if what == "out" && (val.lowercased() == "on" || val.lowercased() == "off") {
                    add(.command("GEN:OUT \(val.uppercased())"))
                } else if ["freq", "duty", "amp"].contains(what) && !val.isEmpty {
                    add(.command("GEN:\(what.uppercased()) \(val)"))
                } else {
                    fail("gen wave <name> | freq <hz> | duty <%> | amp <V> | out on|off")
                }
            case "key":
                let k = arg(0).uppercased()
                if Cmd.keys.contains(k) {
                    add(.command("KEY \(k)\(arg(1).lowercased() == "long" ? " LONG" : "")"))
                } else {
                    fail("unknown key \"\(arg(0))\"")
                }
            case "send":
                if args.isEmpty { fail("send <command>") } else { add(.command(args.joined(separator: " "))) }
            case "wait":
                if let ms = parseDuration(arg(0)) { add(.wait(ms: ms)) } else { fail("bad duration \"\(arg(0))\"") }
            case "expect":
                switch parseExpect(args) {
                case .error(let msg): fail(msg)
                case let .range(lo, hi, base, within): add(.expectRange(lo: lo, hi: hi, base: base, withinMs: within))
                case let .text(t, within): add(.expectText(t, withinMs: within))
                }
            case "note":
                var t = args.joined(separator: " ")
                if t.hasPrefix("\"") { t.removeFirst() }
                if t.hasSuffix("\"") { t.removeLast() }
                add(.note(t))
            default:
                fail("unknown step \"\(word)\"")
            }
        }
        return ParsedScript(steps: steps, errors: errors)
    }

    /// Numbers in step details: 4 decimals in exponent form outside 1e-3..1e4.
    static func fmt(_ v: Double) -> String {
        if abs(v) >= 1e4 || (abs(v) < 1e-3 && v != 0) { return JSFormat.exponential(v, 4) }
        return JSFormat.number(Double(JSFormat.precision(v, 6)) ?? v)
    }

    static func errorText(_ error: Error) -> String {
        (error as? LocalizedError)?.errorDescription ?? String(describing: error)
    }

    /// Runs the steps in order; `onStep` sees every result as it happens. An
    /// error (command refused, link lost) stops the run, since the meter is
    /// then in an unknown state; once `aborted` is set the rest is skipped.
    public static func run(_ steps: [ScriptStep], context ctx: ScriptContext,
                           onStep: (ScriptStepResult) -> Void = { _ in }) async -> ScriptRun {
        var results: [ScriptStepResult] = []
        var failed = 0
        var passed = 0
        for step in steps {
            if ctx.aborted() {
                results.append(ScriptStepResult(line: step.line, src: step.src, status: .skipped, detail: "aborted"))
                continue
            }
            var r = ScriptStepResult(line: step.line, src: step.src, status: .done)
            do {
                switch step.action {
                case .command(let c):
                    let reply = try await ctx.runner.command(c)
                    if isErrorReply(reply) {
                        throw MeterError.device(String(reply.dropFirst(3)).trimmingCharacters(in: .whitespaces))
                    }
                    r.detail = reply
                case .wait(let ms):
                    try await ctx.sleep(ms)
                case .note(let t):
                    r.detail = t
                case .expectRange, .expectText:
                    let within = step.within ?? 3000
                    let deadline = ctx.now() + within
                    var last: ScriptReading?
                    var ok = false
                    while !ok && ctx.now() <= deadline && !ctx.aborted() {
                        last = await ctx.nextReading(max(50, deadline - ctx.now()))
                        guard let got = last else { break }
                        switch step.action {
                        case .expectText(let t, _):
                            ok = got.value == t
                        case let .expectRange(lo, hi, base, _):
                            if let v = got.v { ok = (base == nil || got.base == base) && v >= lo && v <= hi }
                        default:
                            break
                        }
                    }
                    r.status = ok ? .pass : .fail
                    let want: String
                    if case .expectRange(let lo, let hi, let base, _) = step.action {
                        want = "\(fmt(lo))..\(fmt(hi)) \(base ?? "")".trimmingCharacters(in: .whitespaces)
                    } else {
                        want = step.text ?? ""
                    }
                    let got: String
                    if let last {
                        if let v = last.v { got = "\(fmt(v)) \(last.base)" } else { got = last.value.isEmpty ? "—" : last.value }
                    } else {
                        got = "no reading"
                    }
                    r.detail = "\(got) (\(want))"
                    r.measured = last?.v
                }
            } catch {
                r.status = .error
                r.detail = errorText(error)
            }
            if r.status == .pass { passed += 1 }
            if r.status == .fail || r.status == .error { failed += 1 }
            results.append(r)
            onStep(r)
            if r.status == .error { break }   // the meter is in an unknown state
        }
        return ScriptRun(passed: passed, failed: failed, results: results)
    }

    /// The run as CSV (with a BOM): "# key: value" lines, then line,step,status,detail.
    public static func reportCsv(_ results: [ScriptStepResult], meta: [(key: String, value: String)] = []) -> String {
        func q(_ s: String) -> String { "\"" + s.replacingOccurrences(of: "\"", with: "\"\"") + "\"" }
        let head = meta.map { "# \($0.key): \($0.value)" }
        let rows = results.map { "\($0.line),\(q($0.src)),\($0.status.rawValue),\(q($0.detail))" }
        return csvBOM + (head + ["line,step,status,detail"] + rows).joined(separator: "\n") + "\n"
    }
}
