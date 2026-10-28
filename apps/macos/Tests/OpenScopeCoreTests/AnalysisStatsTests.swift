// Ported from apps/desktop/test/analysis.test.mjs and features.test.mjs:
// statistics, battery test, servo, alarms.
import XCTest
@testable import OpenScopeCore

final class AnalysisStatsTests: XCTestCase {
    func testHistogramFitAndDrift() throws {
        let h = try XCTUnwrap(Histogram([1, 2, 2, 3, 3, 3, 4, 4, 5], bins: 5))
        XCTAssertEqual(h.counts, [1, 2, 3, 2, 1])
        XCTAssertEqual(h.mean, 3)
        XCTAssertEqual(h.std, 1.5.squareRoot(), accuracy: 1e-12)
        XCTAssertEqual(h.n, 9)
        XCTAssertEqual(Histogram([7, 7, 7])?.counts, [3])
        XCTAssertNil(Histogram([]))
        let auto = try XCTUnwrap(Histogram((0..<1000).map { sin(Double($0)) }))
        XCTAssertTrue((5...60).contains(auto.counts.count))
        XCTAssertEqual(auto.counts.reduce(0, +), 1000)
        let fit = try XCTUnwrap(LinearFit(xs: [0, 1, 2, 3], ys: [1, 3, 5, 7]))
        XCTAssertEqual([fit.slope, fit.intercept, fit.r2], [2, 1, 1])
        XCTAssertNil(LinearFit(xs: [1, 1], ys: [1, 2]))
        XCTAssertNil(LinearFit(xs: [1], ys: [1]))
        // 1 mV per minute over ten minutes of readings
        let times = (0...600).map { 1e6 + Double($0) * 1000 }
        let d = try XCTUnwrap(Drift(times: times, values: times.map { 5 + ($0 - 1e6) / 60000 * 0.001 }))
        XCTAssertEqual(d.perMin, 0.001, accuracy: 1e-12)
        XCTAssertEqual(d.perHour, 0.06, accuracy: 1e-10)
        XCTAssertNil(Drift(times: [], values: []))
        XCTAssertEqual(Statistics.medianStep([0, 1000, 2000, 9000]), 1)
        XCTAssertNil(Statistics.medianStep([0]))
    }

    func testAllanDeviationKnownCases() {
        // alternating ±1: averages over even m are 0, m = 1 gives σ² = ½·E[(Δ)²] = ½·4 = 2
        let alt = (0..<64).map { $0 % 2 != 0 ? 1.0 : -1.0 }
        let a = Statistics.allanDeviation(alt, tau0: 1)
        XCTAssertEqual(a[0].adev, 2.0.squareRoot(), accuracy: 1e-12)
        XCTAssertLessThan(a[1].adev, 1e-12)
        XCTAssertEqual(a.map(\.tau), [1, 2, 4, 8, 16])
        XCTAssertEqual(a[0].terms, 63)
        // a constant has zero deviation; τ scales with tau0
        XCTAssertTrue(Statistics.allanDeviation([Double](repeating: 3, count: 20), tau0: 0.5)
            .allSatisfy { $0.adev == 0 && $0.tau.truncatingRemainder(dividingBy: 0.5) == 0 })
        // white noise falls about as 1/sqrt(τ)
        var x = 7.0
        let white = (0..<4096).map { _ -> Double in
            x = (x * 1_103_515_245 + 12345).truncatingRemainder(dividingBy: 2_147_483_648)
            return x / 2_147_483_648 - 0.5
        }
        let w = Statistics.allanDeviation(white, tau0: 1)
        let ratio = w[4].adev / w[0].adev   // τ 16 vs 1: expect 1/4
        XCTAssertTrue(ratio > 0.2 && ratio < 0.3, "\(ratio)")
        XCTAssertEqual(Statistics.allanDeviation([1, 2]), [])
    }

    func testBatteryLoadModeTrapezoidsCutoffGaps() throws {
        var b = BatteryTest(BatteryConfig(mode: .load, loadOhm: 10, cutoffV: 3.0, confirm: 2))
        try b.begin(now: 0)
        // 4.0 V for one hour in 1 s steps across 10 Ω: 400 mA -> 400 mAh, 1.6 Wh
        for s in 0...3600 { b.add(t: Double(s) * 1000, v: 4.0, base: "V") }
        XCTAssertEqual(b.mAh, 400, accuracy: 1e-6)
        XCTAssertEqual(b.wh, 1.6, accuracy: 1e-9)
        // a 20 s gap is not integrated
        b.add(t: 3620 * 1000, v: 4.0, base: "V")
        XCTAssertEqual(b.mAh, 400, accuracy: 1e-6)
        b.add(t: 3621 * 1000, v: 2.0, base: "Ω")   // another quantity: skipped
        XCTAssertEqual(b.skipped, 1)
        XCTAssertNil(b.add(t: 3622 * 1000, v: 2.9, base: "V"))
        XCTAssertEqual(b.add(t: 3623 * 1000, v: 2.9, base: "V"), .cutoff)
        XCTAssertFalse(b.active)
        XCTAssertEqual(b.done, .cutoff)
        XCTAssertEqual(b.minV, 2.9)
        XCTAssertNil(b.add(t: 3624 * 1000, v: 2.9, base: "V"))
        XCTAssertEqual(b.elapsedS(now: 9e9), 3623)
        let csv = b.csv.components(separatedBy: "\n")
        XCTAssertEqual(csv[0], "time,elapsed_s,voltage_v,current_a,power_w,charge_mah,energy_wh")
        XCTAssertEqual(csv[2], "1970-01-01T00:00:01.000Z,1.0,4.0000,0.40000,1.60000,0.111,0.00044")
        XCTAssertEqual(BatteryTest.hms(3723.9), "01:02:03")
    }

    func testBatteryCurrentModeRampRefusesBadLoad() throws {
        var b = BatteryTest(BatteryConfig(mode: .current, nominalV: 3.7))
        XCTAssertEqual(b.elapsedS(now: 5), 0)
        try b.begin(now: 0)
        b.add(MeterSample(t: 0, v: 0, base: "A"))
        b.add(MeterSample(t: 10 * 1000, v: -1, base: "A"))   // sign of the leads does not matter
        // trapezoid 0..1 A over 10 s = 5 As = 1.3889 mAh
        XCTAssertEqual(b.mAh, 5000 / 3600, accuracy: 1e-9)
        XCTAssertEqual(b.wh, 5 * 3.7 / 3600, accuracy: 1e-12)
        XCTAssertNil(b.add(t: 11000, v: 4, base: "V"))
        XCTAssertEqual(b.skipped, 1)
        XCTAssertEqual(b.elapsedS(now: 12000), 12)
        XCTAssertFalse(b.configure { $0.mode = .load })   // not while running
        b.stop()
        XCTAssertEqual(b.done, .stopped)
        XCTAssertTrue(b.configure { $0.mode = .load })
        XCTAssertEqual(b.config.mode, .load)
        var bad = BatteryTest(BatteryConfig(mode: .load, loadOhm: 0))
        XCTAssertThrowsError(try bad.begin(now: 0)) { XCTAssertEqual($0.localizedDescription, "load resistance must be > 0") }
    }

    func testServoExactPulsesWholePercentDuty() throws {
        for ms in [0.5, 1.0, 1.5, 2.0, 2.5] {
            let s = try XCTUnwrap(Servo.settings(pulseMs: ms))
            XCTAssertTrue((40...60).contains(s.freqHz))
            XCTAssertLessThan(s.errorUs, 1, "\(ms): \(s.errorUs)")
            XCTAssertEqual(10 * Double(s.duty) / Double(s.freqHz), s.pulseMs, accuracy: 1e-12)
        }
        XCTAssertEqual(Servo.settings(pulseMs: 1.5), ServoSettings(freqHz: 40, duty: 6, pulseMs: 1.5, errorUs: 0))
        var ms = 0.5
        while ms <= 2.5 {
            XCTAssertLessThanOrEqual(try XCTUnwrap(Servo.settings(pulseMs: ms)).errorUs, 25, "\(ms)")
            ms += 0.01
        }
        XCTAssertEqual(Servo.settings(pulseMs: 9)?.pulseMs, 2.5)   // clamped
        XCTAssertNil(Servo.settings(pulseMs: 1.5, minHz: 1000, maxHz: 2000))
        XCTAssertEqual(Servo.sweepPulse(t: 0), 1.0)
        XCTAssertEqual(Servo.sweepPulse(t: 2), 2.0)
        XCTAssertEqual(Servo.sweepPulse(t: 3), 1.5)
        XCTAssertEqual(Servo.sweepPulse(t: 5), 1.5)
    }

    func testAlarmsWithHysteresis() {
        XCTAssertEqual(Units.parseSi("4.7k"), 4700)
        XCTAssertEqual(Units.parseSi("10m"), 0.01)
        XCTAssertEqual(Units.parseSi("2,5"), 2.5)
        XCTAssertEqual(Units.parseSi("1µ"), 1e-6)
        XCTAssertEqual(Units.parseSi(" -3 M "), -3e6)
        XCTAssertNil(Units.parseSi("abc"))
        XCTAssertNil(Units.parseSi(nil))
        XCTAssertNil(Units.parseSi("1K"))   // case matters
        var a = Alarm()
        a.config = AlarmConfig(enabled: true, low: 4.9, high: 5.1, hysteresisPct: 1, base: "V")
        let s = { (v: Double) in MeterSample(t: 0, v: v, base: "V") }
        XCTAssertNil(a.update(s(5.0)))
        XCTAssertEqual(a.update(s(5.2)), .high)
        XCTAssertNil(a.update(s(5.07)))          // within the hysteresis band
        XCTAssertEqual(a.update(s(5.0)), .ok)
        XCTAssertEqual(a.update(s(4.8)), .low)
        XCTAssertEqual(a.update(s(5.3)), .high)   // jumps straight across
        XCTAssertEqual(a.update(MeterSample(t: 0, v: 100, base: "Ω")), .ok)   // another quantity: no alarm
        a.configure { $0.enabled = false }
        XCTAssertNil(a.update(s(9)))
        XCTAssertEqual(a.config.high, 5.1)   // the rest of the settings is kept
        XCTAssertEqual(a.state, .ok)
    }
}
