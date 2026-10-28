// Ported from apps/desktop/test/features.test.mjs and analysis.test.mjs:
// measurements, spectrum, mask, power, V-I, references, PWL / CSV -> ARB.
import XCTest
@testable import OpenScopeCore

final class AnalysisScopeTests: XCTestCase {
    /// A 2 kHz sine of 1 V amplitude on CH1 and a 1 kHz 0..3.3 V square on
    /// CH2, 2048 samples at 1 µs (what the demo capture holds).
    private func demoCapture() -> WaveCapture {
        let sampleNs = 1000.0
        var ch1: [Double] = []
        var ch2: [Double] = []
        for k in 0..<2048 {
            let t = Double(k) * sampleNs * 1e-9
            ch1.append(1000 * sin(2 * Double.pi * 2000 * t))
            ch2.append((t * 1000).truncatingRemainder(dividingBy: 1) < 0.5 ? 3300 : 0)
        }
        return WaveCapture(sampleNs: sampleNs, vdivMv: [500, 1000], ch1: ch1, ch2: ch2)
    }

    func testMeasurementsSpectrumPwl() throws {
        let w = demoCapture()
        let m = try XCTUnwrap(WaveMeasurements(samples: w.ch1, sampleNs: w.sampleNs))
        XCTAssertEqual(m.vpp, 2000, accuracy: 40)
        XCTAssertEqual(m.rms, 707, accuracy: 15)
        XCTAssertEqual(try XCTUnwrap(m.freqHz), 2000, accuracy: 20)
        XCTAssertEqual(m.mean, 0, accuracy: 10)   // 4.1 periods: not quite zero
        let sq = try XCTUnwrap(WaveMeasurements(samples: w.ch2, sampleNs: w.sampleNs))
        XCTAssertEqual(try XCTUnwrap(sq.freqHz), 1000, accuracy: 10)
        XCTAssertEqual(try XCTUnwrap(sq.duty), 50, accuracy: 3)
        let sp = try XCTUnwrap(Spectrum(samplesMv: w.ch1, sampleNs: w.sampleNs))
        XCTAssertEqual(sp.db.count, 1024)
        XCTAssertLessThanOrEqual(abs(sp.peak.hz - 2000), 2 * sp.binHz, "peak \(sp.peak.hz)")
        XCTAssertEqual(sp.peak.db, 0, accuracy: 1.5)   // 1 V amplitude
        XCTAssertNil(Spectrum(samplesMv: [Double](repeating: 1, count: 15), sampleNs: 1))
        let pwl = PWL.toPwl(samplesMv: Array(w.ch1[0..<3]), sampleNs: 20).components(separatedBy: "\n")
        XCTAssertEqual(pwl[0], "* OpenScope F2C23T capture, 3 samples, 20 ns/sample")
        XCTAssertEqual(pwl[1], "0.000000e+0 " + String(format: "%.4f", w.ch1[0] / 1000))
        XCTAssertTrue(pwl[2].hasPrefix("2.000000e-8 "), pwl[2])
        XCTAssertNil(WaveMeasurements(samples: [], sampleNs: 1))
        XCTAssertNil(WaveMeasurements(samples: [5, 5, 5], sampleNs: 1)?.freqHz)
        XCTAssertEqual(PWL.toPwl(samplesMv: [0, 1, 2, 3], sampleNs: 1, decimate: 2).components(separatedBy: "\n").count, 4)
    }

    func testFFTOfAnImpulseIsFlat() {
        var re = [Double](repeating: 0, count: 8)
        var im = [Double](repeating: 0, count: 8)
        re[0] = 1
        FFT.inPlace(re: &re, im: &im)
        for k in 0..<8 {
            XCTAssertEqual(re[k], 1, accuracy: 1e-12)
            XCTAssertEqual(im[k], 0, accuracy: 1e-12)
        }
    }

    func testPassFailMask() throws {
        let ref = (0..<200).map { 1000 * sin(Double($0) / 10) }
        let mask = WaveMask(learning: ref, tolMv: 50, slack: 1)
        XCTAssertTrue(mask.check(ref.map { $0 + 30 }).pass)
        var glitch = ref
        glitch[120] += 400
        let r = mask.check(glitch)
        XCTAssertFalse(r.pass)
        XCTAssertEqual(r.first, 120)
        XCTAssertEqual(r.violations, 1)
        var t = MaskTester()
        XCTAssertNil(t.check(ref))
        t.learn(ref, tolMv: 50)
        t.check(ref)
        t.check(glitch)
        XCTAssertEqual(t.passed, 1)
        XCTAssertEqual(t.failed, 1)
        XCTAssertEqual(t.last?.pass, false)
        t.reset()
        XCTAssertNil(t.mask)
    }

    func testPowerResistiveAndReactiveLoads() throws {
        let n = 2000
        let sampleNs = 10000.0
        let f = 250.0
        var v: [Double] = [], i: [Double] = [], j: [Double] = []
        for k in 0..<n {
            let ph = 2 * Double.pi * f * Double(k) * sampleNs * 1e-9
            v.append(1000 * sin(ph))               // 1 V peak at the input
            i.append(500 * sin(ph))                // 0.5 V on CH2
            j.append(500 * sin(ph - Double.pi / 3))   // 60° lag
        }
        let r = try XCTUnwrap(PowerAnalysis(ch1Mv: v, ch2Mv: i, sampleNs: sampleNs, probe: 10, ampsPerVolt: 2))
        // 10 V peak, 1 A peak: P = 10·1/2 = 5 W, PF 1
        XCTAssertEqual(r.pAvg, 5, accuracy: 0.02)
        XCTAssertEqual(r.vRms, 10 / 2.0.squareRoot(), accuracy: 0.02)
        XCTAssertEqual(try XCTUnwrap(r.pf), 1, accuracy: 0.001)
        XCTAssertEqual(try XCTUnwrap(r.freqHz), f, accuracy: 1)
        XCTAssertEqual(r.energyJ, 5 * 0.02, accuracy: 0.001)
        XCTAssertEqual(r.durationS, 0.02, accuracy: 1e-12)
        XCTAssertEqual(r.periods, 3)   // the crossing at sample 0 is not armed
        XCTAssertEqual(r.p.count, n)
        let q = try XCTUnwrap(PowerAnalysis(ch1Mv: v, ch2Mv: j, sampleNs: sampleNs, probe: 10, ampsPerVolt: 2))
        XCTAssertEqual(try XCTUnwrap(q.pf), 0.5, accuracy: 0.01)
        XCTAssertEqual(q.reactive, 5 * sin(Double.pi / 3), accuracy: 0.05)
        XCTAssertNil(PowerAnalysis(ch1Mv: [0], ch2Mv: [0], sampleNs: 1))
        // DC: no periods, averaged over the whole capture, no power factor without current
        let dc = try XCTUnwrap(PowerAnalysis(ch1Mv: [1000, 1000], ch2Mv: [0, 0], sampleNs: 1))
        XCTAssertEqual(dc.periods, 0)
        XCTAssertNil(dc.freqHz)
        XCTAssertNil(dc.pf)
    }

    func testVIResistorDiodeRange() throws {
        let n = 400
        var v: [Double] = [], ir: [Double] = [], id: [Double] = []
        for k in 0..<n {
            let x = 3000 * sin(2 * Double.pi * Double(k) / Double(n))   // mV at CH1
            v.append(x)
            ir.append(x / 1000 / 1000 * 100 * 1000)   // 1 kΩ, 100 Ω shunt -> CH2 mV
            id.append(x > 600 ? (x - 600) * 0.5 : 0)
        }
        let r = XYPairs(ch1Mv: v, ch2Mv: ir, shuntOhm: 100)
        let s = try XCTUnwrap(VISummary(v: r.x, i: r.y))
        XCTAssertEqual(s.ohms, 1000, accuracy: 1)
        XCTAssertTrue(s.linear)
        XCTAssertEqual(VIKind(s), .resistor)
        let d = XYPairs(ch1Mv: v, ch2Mv: id, shuntOhm: 100)
        let sd = try XCTUnwrap(VISummary(v: d.x, i: d.y))
        XCTAssertEqual(VIKind(sd), .diode)
        let knee = try XCTUnwrap(sd.kneeFwd)
        XCTAssertTrue(knee > 0.6 && knee < 0.9, "\(knee)")
        XCTAssertNil(sd.kneeRev)
        XCTAssertEqual(VIKind(VISummary(v: v.map { $0 / 1000 }, i: [Double](repeating: 0, count: n))), .open)
        XCTAssertEqual(VIKind(nil), .open)
        XCTAssertNil(VISummary(v: [], i: []))
        // a zener conducts both ways past its knees
        let z = v.map { x -> Double in x > 600 ? (x - 600) * 0.5 : (x < -2000 ? (x + 2000) * 0.5 : 0) }
        XCTAssertEqual(VIKind(VISummary(v: v.map { $0 / 1000 }, i: z.map { $0 / 1000 / 100 })), .zener)
        XCTAssertEqual(VICurve.niceRange([0.3, -0.71]), 1)
        XCTAssertEqual(VICurve.niceRange([0.0042]), 0.005, accuracy: 1e-15)
        XCTAssertEqual(VICurve.niceRange([]), 1)
        XCTAssertEqual(XYPairs(ch1Mv: [1000, 2000], ch2Mv: [500]).y, [0.5])
    }

    func testReferenceWaveformsJsonRoundTripValidation() throws {
        var refs = RefStore()
        XCTAssertFalse(refs.any)
        refs.save(.A, wave: WaveCapture(sampleNs: 20, vdivMv: [500, 1000], ch1: [1, 2, 3], ch2: [4, 5, 6]), label: "golden")
        XCTAssertTrue(refs.any)
        let json = try refs.jsonString()
        XCTAssertTrue(json.contains("\"format\":\"openscope-ref\""), json)
        XCTAssertTrue(json.contains("\"version\":1"), json)
        var other = RefStore()
        XCTAssertEqual(try other.load(json: json), [.A])
        XCTAssertEqual(other[.A]?.ch2, [4, 5, 6])
        XCTAssertEqual(other[.A]?.label, "golden")
        XCTAssertEqual(other[.A]?.vdivMv, [500, 1000])
        XCTAssertThrowsError(try other.load(json: "{\"format\":\"x\"}")) {
            XCTAssertEqual($0 as? RefError, .notReferenceFile)
            XCTAssertEqual($0.localizedDescription, "not an OpenScope reference file")
        }
        XCTAssertThrowsError(try other.load(json: "not json")) { XCTAssertEqual($0 as? RefError, .notReferenceFile) }
        let bad = #"{"format":"openscope-ref","refs":{"B":{"ch1":[1,"x"],"ch2":[1,2],"sampleNs":1}}}"#
        XCTAssertThrowsError(try other.load(json: bad)) {
            XCTAssertEqual($0 as? RefError, .badReference(.B))
            XCTAssertEqual($0.localizedDescription, "bad reference B")
        }
        let short = #"{"format":"openscope-ref","refs":{"A":{"ch1":[1],"ch2":[1],"sampleNs":1}}}"#
        XCTAssertThrowsError(try other.load(json: short))
        // a file from the desktop app: no vdiv, a long label, a null slot
        let desktop = #"{"format":"openscope-ref","version":1,"refs":{"A":null,"B":{"ch1":[0,1.5],"ch2":[2,3],"sampleNs":40,"label":"\#(String(repeating: "x", count: 50))"}}}"#
        var third = RefStore()
        XCTAssertEqual(try third.load(json: desktop), [.B])
        XCTAssertEqual(third[.B]?.vdivMv, [0, 0])
        XCTAssertEqual(third[.B]?.label.count, 40)
        other.clear(.A)
        XCTAssertFalse(other.any)
        // the default label is the UTC time of day
        var timed = RefStore()
        timed.save(.B, wave: WaveCapture(sampleNs: 1, vdivMv: [], ch1: [1, 2], ch2: [3, 4]),
                   now: Date(timeIntervalSince1970: 1_793_190_896.789))
        XCTAssertEqual(timed[.B]?.label, "12:34:56")
        timed.clear()
        XCTAssertFalse(timed.any)
    }

    // MARK: PWL / CSV -> ARB

    func testSpiceNumbers() {
        XCTAssertEqual(PWL.parseSpiceNumber("2.5u")!, 2.5e-6, accuracy: 1e-20)
        XCTAssertEqual(PWL.parseSpiceNumber("1m"), 1e-3)
        XCTAssertEqual(PWL.parseSpiceNumber("1M"), 1e-3)   // SPICE: M is milli
        XCTAssertEqual(PWL.parseSpiceNumber("1meg"), 1e6)
        XCTAssertEqual(PWL.parseSpiceNumber("1MEG"), 1e6)
        XCTAssertEqual(PWL.parseSpiceNumber("10k"), 1e4)
        XCTAssertEqual(PWL.parseSpiceNumber("3.3V"), 3.3)
        XCTAssertEqual(PWL.parseSpiceNumber("1e-3s"), 1e-3)
        XCTAssertEqual(PWL.parseSpiceNumber("-.5"), -0.5)
        XCTAssertEqual(PWL.parseSpiceNumber("+2."), 2)
        XCTAssertEqual(PWL.parseSpiceNumber(" 1µ "), 1e-6)
        XCTAssertNil(PWL.parseSpiceNumber("abc"))
        XCTAssertNil(PWL.parseSpiceNumber(""))
    }

    func testPwlImportFilesInlineContinuationsRelativeTimes() throws {
        let file = "* LTspice\n0 0\n1m 1\n2m 0 ; comment\n"
        XCTAssertEqual(try PWL.fromPwl(file), [PWLPoint(t: 0, v: 0), PWLPoint(t: 1e-3, v: 1), PWLPoint(t: 2e-3, v: 0)])
        let inline = "V1 in 0 PWL(0 0 1u 3.3\n+ 2u 3.3 +1u 0)"
        let p = try PWL.fromPwl(inline)
        XCTAssertEqual(p.count, 4)
        XCTAssertEqual(p[3].t, 3e-6, accuracy: 1e-15)
        XCTAssertEqual(try PWL.fromPwl("time voltage\r\n0 1\r\n1 2"), [PWLPoint(t: 0, v: 1), PWLPoint(t: 1, v: 2)])
        XCTAssertThrowsError(try PWL.fromPwl("0 0\n2 1\n1 0")) {
            XCTAssertEqual($0.localizedDescription, "PWL time must not go backwards")
        }
        XCTAssertThrowsError(try PWL.fromPwl("0 0")) { XCTAssertEqual($0 as? PWLError, .tooFewPoints) }
        XCTAssertThrowsError(try PWL.fromPwl("0 0\n1 x")) {
            XCTAssertEqual($0.localizedDescription, "bad PWL point near \"1 x\"")
        }
        // round trip with the exporter
        let back = try PWL.fromPwl(PWL.toPwl(samplesMv: [0, 1000, -500], sampleNs: 1000))
        XCTAssertEqual(back.map(\.v), [0, 1, -0.5])
        XCTAssertEqual(back[2].t, 2e-6, accuracy: 1e-12)
    }

    func testCsvImportColumnsHeadersDecimalComma() throws {
        XCTAssertEqual(try PWL.fromCsv("value\n1\n2\n3").map(\.v), [1, 2, 3])
        XCTAssertTrue(try PWL.fromCsv("1\n2")[0].uniform)
        XCTAssertEqual(try PWL.fromCsv("t;v\n0;1,5\n0,001;2,5"), [PWLPoint(t: 0, v: 1.5), PWLPoint(t: 0.001, v: 2.5)])
        XCTAssertEqual(try PWL.fromCsv("# c\ntime,volts\n0,0\n1m,1\n"), [PWLPoint(t: 0, v: 0), PWLPoint(t: 1e-3, v: 1)])
        XCTAssertEqual(try PWL.fromCsv("\u{FEFF}t\tv\r\n0\t1\r\n1\t2").map(\.v), [1, 2])
        XCTAssertThrowsError(try PWL.fromCsv("1\nx")) { XCTAssertEqual($0.localizedDescription, "bad CSV row: x") }
        XCTAssertThrowsError(try PWL.fromCsv("0,1\n1")) { XCTAssertEqual($0 as? PWLError, .badCsvRow("1")) }
        XCTAssertThrowsError(try PWL.fromCsv("0,1\n-1,2")) { XCTAssertEqual($0 as? PWLError, .csvBackwards) }
        XCTAssertThrowsError(try PWL.fromCsv("header\n1")) { XCTAssertEqual($0 as? PWLError, .tooFewRows) }
    }

    func testResamplingAndArbBytes() throws {
        // triangle 0..1..0 -> 8 points, no endpoint duplicate
        let tri = PWL.resample([PWLPoint(t: 0, v: 0), PWLPoint(t: 1, v: 1), PWLPoint(t: 2, v: 0)], n: 8)
        XCTAssertEqual(tri, [0, 0.25, 0.5, 0.75, 1, 0.75, 0.5, 0.25])
        // uniform samples wrap around
        XCTAssertEqual(PWL.resample(try PWL.fromCsv("0\n1"), n: 4), [0, 0.5, 1, 0.5])
        XCTAssertEqual(PWL.resample([PWLPoint(t: 0, v: 1), PWLPoint(t: 1, v: 2)], n: 99999).count, 2048)
        XCTAssertEqual(PWL.resample([PWLPoint(t: 0, v: 1), PWLPoint(t: 1, v: 2)], n: 0).count, 2)
        XCTAssertEqual(PWL.resample([PWLPoint(t: 1, v: 7), PWLPoint(t: 1, v: 8)], n: 3), [7, 7, 7])
        XCTAssertEqual(PWL.resample([], n: 8), [])
        let a = PWL.toArbBytes([-1, 0, 1])
        XCTAssertEqual(a.bytes, [0, 128, 255])
        XCTAssertEqual(a.vpp, 2)
        XCTAssertEqual(a.min, -1)
        XCTAssertEqual(a.max, 1)
        XCTAssertEqual(PWL.toArbBytes([5, 5]).bytes, [128, 128])
        XCTAssertEqual(PWL.periodOf([PWLPoint(t: 0, v: 0), PWLPoint(t: 0.02, v: 1)]), 0.02)
        XCTAssertNil(PWL.periodOf(try PWL.fromCsv("1\n2")))
        // the bytes fit the ARB upload
        let lines = try Cmd.arbUpload(PWL.toArbBytes(tri).bytes)
        XCTAssertEqual(lines.first, "ARB:LOAD 8")
    }
}
