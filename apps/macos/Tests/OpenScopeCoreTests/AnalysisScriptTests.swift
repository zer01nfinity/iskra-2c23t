// Ported from apps/desktop/test/features.test.mjs: test scripts.
import XCTest
@testable import OpenScopeCore

/// A meter that answers OK and refuses "BAD"; records what was sent.
private final class ScriptFakeRunner: CommandRunner, @unchecked Sendable {
    private let lock = NSLock()
    private var log: [String] = []
    var sent: [String] { lock.withLock { log } }

    func command(_ text: String) async throws -> String {
        lock.withLock { log.append(text) }
        if text == "BAD" { throw MeterError.device("unknown command, try HELP") }
        if text == "ERRREPLY" { return "ERR out of range" }
        return "OK"
    }

    func block(_ text: String) async throws -> Data { Data() }
}

/// A clock that only moves when a reading is taken or the script sleeps.
private final class FakeClock: @unchecked Sendable {
    private let lock = NSLock()
    private var t = 0.0
    var now: Double { lock.withLock { t } }
    func advance(_ ms: Double) { lock.withLock { t += ms } }
}

final class AnalysisScriptTests: XCTestCase {
    func testParsing() {
        let parsed = TestScript.parse("""

            # rail check
            mode dcv
            wait 1s
            expect 4.9..5.1 V
            expect 5 ±2% V within 2s
            expect 4700m..5200m v
            expect 10k ±1% Ω
            expect OPEN
            gen freq 1k
            gen out on
            key f1 long
            send SCOPE:RUN   # comment
            note "board 17"
            bogus
            mode XYZ
            expect 5..4 V
            """)
        let steps = parsed.steps
        XCTAssertEqual(parsed.errors.map(\.line), [15, 16, 17])
        XCTAssertEqual(parsed.errors[0].msg, "unknown step \"bogus\"")
        XCTAssertEqual(parsed.errors[1].msg, "unknown mode \"XYZ\"")
        XCTAssertEqual(parsed.errors[2].msg, "bad limits \"5..4\"")
        XCTAssertEqual(steps[0].command, "MEAS:MODE DCV")
        XCTAssertEqual(steps[1].ms, 1000)
        XCTAssertEqual(steps[2].lo, 4.9)
        XCTAssertEqual(steps[2].hi, 5.1)
        XCTAssertEqual(steps[2].base, "V")
        XCTAssertEqual(steps[2].within, 3000)
        XCTAssertEqual(steps[3].lo ?? 0, 4.9, accuracy: 1e-9)
        XCTAssertEqual(steps[3].within, 2000)
        XCTAssertEqual(steps[4].lo ?? 0, 4.7, accuracy: 1e-9)
        XCTAssertEqual(steps[4].base, "V")
        XCTAssertEqual(steps[5].lo, 9900)
        XCTAssertEqual(steps[5].hi, 10100)
        XCTAssertEqual(steps[5].base, "Ω")
        XCTAssertEqual(steps[6].action, .expectText("OPEN", withinMs: 3000))
        XCTAssertEqual(steps[7].command, "GEN:FREQ 1k")
        XCTAssertEqual(steps[8].command, "GEN:OUT ON")
        XCTAssertEqual(steps[9].command, "KEY F1 LONG")
        XCTAssertEqual(steps[10].command, "SCOPE:RUN")
        XCTAssertEqual(steps[10].src, "send SCOPE:RUN")
        XCTAssertEqual(steps[11].text, "board 17")
        XCTAssertEqual(steps[11].op, "note")
    }

    func testParsingErrorsAndForms() {
        let p = TestScript.parse("""
            gen wave sine
            gen wave bogus
            screen scope
            screen moon
            key OK
            key NOPE
            send
            wait 2x
            wait 2m
            expect 5 +-0.1 mA
            expect 5 ±0.1 parsecs
            expect 5 V within soon
            expect 5
            expect -1..1
            expect "LIVE"\r
            """)
        XCTAssertEqual(p.steps.map(\.line), [1, 3, 5, 9, 10, 14, 15])
        XCTAssertEqual(p.steps[0].command, "GEN:WAVE SINE")
        XCTAssertEqual(p.steps[1].command, "SCREEN SCOPE")
        XCTAssertEqual(p.steps[2].command, "KEY OK")
        XCTAssertEqual(p.steps[3].ms, 120_000)
        XCTAssertEqual(p.steps[4].lo ?? 0, 4.9e-3, accuracy: 1e-12)
        XCTAssertEqual(p.steps[4].base, "A")
        XCTAssertNil(p.steps[5].base)
        XCTAssertEqual(p.steps[6].text, "LIVE")
        XCTAssertEqual(p.errors.map(\.msg), [
            "gen wave <name> | freq <hz> | duty <%> | amp <V> | out on|off",
            "unknown screen \"moon\"",
            "unknown key \"NOPE\"",
            "send <command>",
            "bad duration \"2x\"",
            "unknown unit \"parsecs\"",
            "bad duration \"soon\"",
            "expected \"lo..hi\" or \"nominal ±tol[%]\", got \"5\"",
        ])
    }

    func testRunningAgainstAMeter() async throws {
        let steps = TestScript.parse("mode DCV\nexpect 4.9..5.1 V within 200ms\nexpect 11..13 V within 100ms\nsend BAD\nnote never")
            .steps
        let runner = ScriptFakeRunner()
        let clock = FakeClock()
        let ctx = ScriptContext(runner: runner,
                                nextReading: { _ in
                                    clock.advance(5)
                                    return ScriptReading(value: "5.002", v: 5.002, base: "V")
                                },
                                sleep: { clock.advance($0) },
                                now: { clock.now },
                                aborted: { false })
        var seen: [ScriptStepResult.Status] = []
        let res = await TestScript.run(steps, context: ctx) { seen.append($0.status) }
        XCTAssertEqual(seen, [.done, .pass, .fail, .error])   // stops at the error
        XCTAssertEqual(res.passed, 1)
        XCTAssertEqual(res.failed, 2)
        XCTAssertEqual(res.results.count, 4)
        XCTAssertEqual(res.results[0].detail, "OK")
        XCTAssertEqual(res.results[1].detail, "5.002 V (4.9..5.1 V)")
        XCTAssertEqual(res.results[2].detail, "5.002 V (11..13 V)")
        XCTAssertEqual(res.results[2].measured, 5.002)
        XCTAssertEqual(res.results[3].detail, "unknown command, try HELP")
        XCTAssertEqual(runner.sent, ["MEAS:MODE DCV", "BAD"])
        XCTAssertGreaterThanOrEqual(clock.now, 100)   // the failing expect waited its 100 ms
        let csv = TestScript.reportCsv(res.results, meta: [("board", "17")])
        XCTAssertTrue(csv.hasPrefix("\u{FEFF}# board: 17\nline,step,status,detail\n"), csv)
        XCTAssertTrue(csv.contains("3,\"expect 11..13 V within 100ms\",fail,"), csv)
    }

    func testRunTextExpectationsWaitsErrorRepliesAndAbort() async {
        let steps = TestScript.parse("wait 1s\nexpect OPEN within 50ms\nexpect 1..2 within 60ms\nsend ERRREPLY\nnote x").steps
        let clock = FakeClock()
        let ctx = ScriptContext(runner: ScriptFakeRunner(),
                                nextReading: { _ in
                                    clock.advance(20)
                                    return ScriptReading(value: "OPEN", v: nil, base: "Ω")
                                },
                                sleep: { clock.advance($0) },
                                now: { clock.now },
                                aborted: { false })
        let res = await TestScript.run(steps, context: ctx)
        XCTAssertEqual(res.results.map(\.status), [.done, .pass, .fail, .error])
        XCTAssertEqual(res.results[1].detail, "OPEN (OPEN)")
        XCTAssertEqual(res.results[2].detail, "OPEN (1..2)")
        XCTAssertNil(res.results[2].measured)
        XCTAssertEqual(res.results[3].detail, "out of range")
        XCTAssertGreaterThanOrEqual(clock.now, 1000)

        // no readings at all, then an abort
        let aborted = AbortFlag()
        let quiet = ScriptContext(runner: ScriptFakeRunner(),
                                  nextReading: { _ in
                                      aborted.set()
                                      return nil
                                  },
                                  sleep: { _ in },
                                  now: { 0 },
                                  aborted: { aborted.value })
        let r2 = await TestScript.run(TestScript.parse("expect 1..2 V\nmode DCV\nnote y").steps, context: quiet)
        XCTAssertEqual(r2.results.map(\.status), [.fail, .skipped, .skipped])
        XCTAssertEqual(r2.results[0].detail, "no reading (1..2 V)")
        XCTAssertEqual(r2.results[1].detail, "aborted")
        XCTAssertEqual(r2.failed, 1)
        XCTAssertEqual(TestScript.fmt(12345), "1.2345e+4")
        XCTAssertEqual(TestScript.fmt(0.0001), "1.0000e-4")
        XCTAssertEqual(TestScript.fmt(4.9), "4.9")
        XCTAssertEqual(TestScript.fmt(0), "0")
    }
}

private final class AbortFlag: @unchecked Sendable {
    private let lock = NSLock()
    private var flag = false
    var value: Bool { lock.withLock { flag } }
    func set() { lock.withLock { flag = true } }
}
