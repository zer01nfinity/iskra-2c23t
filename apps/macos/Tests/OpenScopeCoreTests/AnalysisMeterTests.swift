// Ported from apps/desktop/test/domain.test.mjs (meter, trend, recorder) plus
// the JavaScript-compatible number formatting the exports rely on.
import XCTest
@testable import OpenScopeCore

final class AnalysisMeterTests: XCTestCase {
    private func reading(_ line: String) throws -> MeterReading {
        try XCTUnwrap(MeterReading(measAll: line), line)
    }

    func testReadingsOverloadHazardDiodeLiveOtherScreen() throws {
        XCTAssertEqual(describeReading(try reading("OPEN;;RES;;;;;;0;DMM")).aux?.key, "overload")
        XCTAssertEqual(describeReading(try reading("OPEN;;DIODE;;;;;;0;DMM")).aux?.key, "d_open")
        XCTAssertEqual(describeReading(try reading("OL;;DCV;L;;;;;0;DMM")).aux?.key, "beyondRange")
        let hv = describeReading(try reading("230.0;V;ACV;D;;;;;0;DMM"))
        XCTAssertEqual(hv.alert?.key, .hvDanger)
        XCTAssertEqual(hv.tone, .danger)
        guard case .db(let dbv, _)? = hv.aux else { return XCTFail("no dB line: \(String(describing: hv.aux))") }
        XCTAssertEqual(dbv, 47.23, accuracy: 0.01)
        // firmware without the W/D flags: computed locally
        XCTAssertEqual(describeReading(try reading("45.00;V;AUTO;;;;;;0;DMM")).alert?.key, .hvDanger)
        XCTAssertEqual(describeReading(try reading("45.00;V;DCV;;;;;;0;DMM")).alert?.key, .hvWarn)
        XCTAssertEqual(describeReading(try reading("45.00;V;DCV;;;;;;0;DMM")).alert?.level, .warn)
        XCTAssertNil(describeReading(try reading("45.00;V;DCV;R;;;;;0;DMM")).alert)   // relative: no local hazard
        XCTAssertEqual(describeReading(try reading("0.612;V;DIODE;;;;;;0;DMM")).aux?.key, "d_si")
        XCTAssertEqual(describeReading(try reading("L1UE;;LIVE;;;;;;0;DMM")).aux?.key, "live_no")
        let live = describeReading(try reading("LIVE;;LIVE;;;;;;0;DMM"))
        XCTAssertEqual(live.text, "LIVE")
        XCTAssertEqual(live.alert, MeterAlert(key: .liveYes, level: .danger))
        let other = describeReading(try reading(";;DCV;;;;;;0;OTHER"))
        XCTAssertEqual(other.alert?.key, .notDmm)
        XCTAssertEqual(other.text, "----")
        XCTAssertEqual(DiodeClass(volts: 0.3), .schottky)
        XCTAssertEqual(DiodeClass(volts: 2.0), .led)
        XCTAssertEqual(DiodeClass(volts: 0.05), .short)
        XCTAssertEqual(DiodeClass(volts: 5), .high)
    }

    func testTitlesUnitsAndHold() throws {
        let r = describeReading(try reading("4.700;KOHM;RES;H;;;;;0;DMM"))
        XCTAssertEqual(r.title, "Ω")
        XCTAssertEqual(r.text, "4.700")
        XCTAssertEqual(r.unit, "kΩ")
        XCTAssertEqual(r.tone, .held)
        XCTAssertEqual(describeReading(try reading("1.0;V;XYZ;;;;;;0;DMM")).title, "XYZ")
        XCTAssertEqual(describeReading(try reading("1.0;V;;;;;;;0;DMM")).title, "—")
        XCTAssertEqual(meterModeTitles["AC10A"], "AC 10A")
        // a diode reading in Ω (continuity-like) under 50 Ω is a short
        let short = describeReading(try reading("12;OHM;DIODE;;;;;;0;DMM"))
        XCTAssertEqual(short.aux, .diode(.short))
        XCTAssertEqual(short.tone, .ok)
        XCTAssertEqual(MeterDisplay(reading: try reading("OPEN;;RES;;;;;;0;DMM")).tone, .warn)
    }

    func testHeldReadingsAreNotNewTrendSamples() throws {
        XCTAssertNil(MeterSample(reading: try reading("1.000;V;DCV;H;;;;;0;DMM"), t: 1))
        XCTAssertNil(MeterSample(reading: try reading("OPEN;;RES;;;;;;0;DMM"), t: 1))
        XCTAssertNil(MeterSample(reading: try reading("1.000;V;DCV;;;;;;0;OTHER"), t: 1))
        let s = try XCTUnwrap(MeterSample(reading: try reading("2.500;MV;DCV;R;;;;;0;DMM"), t: 5))
        XCTAssertEqual(s.t, 5)
        XCTAssertEqual(s.v, 0.0025, accuracy: 1e-15)
        XCTAssertEqual(s.base, "V")
        XCTAssertEqual(s.raw, "2.500")
        XCTAssertEqual(s.unit, "mV")
        XCTAssertEqual(s.mode, "DCV")
        XCTAssertTrue(s.rel)
    }

    func testTrendBufferRingWindowsUnitChangesColumns() {
        var tb = TrendBuffer(capacity: 5)
        for i in 0..<8 { tb.push(t: Double(i) * 1000, v: Double(i), base: "V") }
        XCTAssertEqual(tb.count, 5)
        XCTAssertEqual(tb.first?.v, 3)
        XCTAssertEqual(tb.last?.v, 7)
        XCTAssertEqual(tb.lowerBound(5500), 3)
        XCTAssertEqual(tb.nearest(5600)?.v, 6)
        XCTAssertEqual(tb.points.map(\.v), [3, 4, 5, 6, 7])
        tb.mark(t: 7000, text: "x")
        XCTAssertEqual(tb.marks.count, 1)
        tb.push(t: 9000, v: 1, base: "Ω")
        XCTAssertEqual(tb.count, 1)
        XCTAssertEqual(tb.base, "Ω")
        XCTAssertTrue(tb.marks.isEmpty)
        XCTAssertNil(TrendBuffer().nearest(0))

        var big = TrendBuffer(capacity: 100_000)
        for i in 0..<100_000 { big.push(t: Double(i), v: sin(Double(i) / 100), base: "V") }
        let c = big.columns(t0: 0, t1: 99999, width: 500)
        XCTAssertLessThanOrEqual(c.cols.count, 500)
        XCTAssertGreaterThan(c.cols.count, 490)
        XCTAssertLessThan(c.min, -0.99)
        XCTAssertGreaterThan(c.max, 0.99)
        for col in c.cols { XCTAssertLessThanOrEqual(col.lo, col.hi) }
    }

    func testCsvBomQuotingRelativeFlagAndMarks() {
        var rec = Recorder()
        rec.toggle(now: 0)
        rec.add(MeterSample(t: 1000, v: 4700, base: "Ω", raw: "4.700", unit: "kΩ", mode: "RES", rel: false))
        rec.add(MeterSample(t: 2000, v: 1, base: "V", raw: "1,000", unit: "V", mode: "DCV", rel: true))
        let csv = rec.csv
        XCTAssertTrue(csv.hasPrefix("\u{FEFF}time,"))
        XCTAssertTrue(csv.contains(",4.700,kΩ,4700.000,Ω,RES,0"), csv)
        XCTAssertTrue(csv.contains(",\"1,000\",V,"), csv)
        XCTAssertTrue(csv.contains("1970-01-01T00:00:01.000Z,1.000,"), csv)
        XCTAssertEqual(rec.durationS(), 2)
        // markers go into the note column of the next sample
        XCTAssertTrue(rec.mark("power on"))
        XCTAssertTrue(rec.mark("load 2 A"))
        rec.add(MeterSample(t: 3000, v: 2, base: "V", raw: "2.000", unit: "V", mode: "DCV"))
        rec.add(MeterSample(t: 4000, v: 2, base: "V", raw: "2.000", unit: "V", mode: "DCV"))
        let marked = Recorder.csv(rec.rows, start: rec.start).components(separatedBy: "\n")
        XCTAssertTrue(marked[0].hasSuffix(",note"))
        XCTAssertTrue(marked[3].hasSuffix(",DCV,0,power on; load 2 A"), marked[3])
        XCTAssertTrue(marked[4].hasSuffix(",DCV,0,"), marked[4])
        XCTAssertEqual(rec.marks, 2)
        rec.toggle(now: 5000)
        XCTAssertFalse(rec.mark("ignored"))   // not recording
        rec.add(MeterSample(t: 6000, v: 2, base: "V"))
        XCTAssertEqual(rec.count, 4)
        // the limit drops the oldest rows
        var small = Recorder(limit: 2)
        small.toggle(now: 0)
        for k in 1...3 { small.add(MeterSample(t: Double(k), v: Double(k), base: "V")) }
        XCTAssertEqual(small.rows.map(\.v), [2, 3])
        XCTAssertEqual(Recorder.fileStamp(Date(timeIntervalSince1970: 1_793_190_896.789)), "2026-10-28-12-34-56")
    }

    func testJavaScriptNumberFormats() {
        XCTAssertEqual(JSFormat.exponential(0, 6), "0.000000e+0")
        XCTAssertEqual(JSFormat.exponential(2e-8, 6), "2.000000e-8")
        XCTAssertEqual(JSFormat.exponential(12345, 4), "1.2345e+4")
        XCTAssertEqual(JSFormat.precision(4700, 7), "4700.000")
        XCTAssertEqual(JSFormat.precision(0.0025, 7), "0.002500000")
        XCTAssertEqual(JSFormat.precision(1.5e-7, 7), "1.500000e-7")
        XCTAssertEqual(JSFormat.precision(12_345_678, 7), "1.234568e+7")
        XCTAssertEqual(JSFormat.precision(0, 3), "0.00")
        XCTAssertEqual(JSFormat.fixed(-0.0, 2), "0.00")
        // exact halves round away from zero like JS, not to even like printf
        XCTAssertEqual(JSFormat.fixed(1.25, 1), "1.3")
        XCTAssertEqual(JSFormat.fixed(0.125, 2), "0.13")
        XCTAssertEqual(JSFormat.fixed(-1.25, 1), "-1.3")
        XCTAssertEqual(JSFormat.fixed(0.5, 0), "1")
        XCTAssertEqual(JSFormat.fixed(1.005, 2), "1.00")   // 1.005 is just below the half
        XCTAssertEqual(JSFormat.precision(2.5, 1), "3")
        XCTAssertEqual(JSFormat.exponential(125, 1), "1.3e+2")
        XCTAssertEqual(JSFormat.number(11), "11")
        XCTAssertEqual(JSFormat.number(5.002), "5.002")
        XCTAssertEqual(JSFormat.round(2.5), 3)
        XCTAssertEqual(JSFormat.round(-2.5), -2)
        XCTAssertEqual(JSFormat.isoTimestamp(ms: 0), "1970-01-01T00:00:00.000Z")
        XCTAssertEqual(JSFormat.isoTimestamp(ms: 1_793_190_896_789), "2026-10-28T12:34:56.789Z")
        XCTAssertEqual(JSFormat.isoTimestamp(ms: 951_782_400_000), "2000-02-29T00:00:00.000Z")
        XCTAssertEqual(JSFormat.isoTimestamp(ms: -1), "1969-12-31T23:59:59.999Z")
    }
}
