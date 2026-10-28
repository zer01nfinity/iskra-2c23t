import XCTest
@testable import OpenScopeCore

final class ProtocolTests: XCTestCase {
    /// tests/fixtures/remote_replies.txt: the same golden lines the firmware is checked against.
    func fixture() throws -> [String: String] {
        let url = URL(fileURLWithPath: #filePath)
            .deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent()
            .deletingLastPathComponent().deletingLastPathComponent()
            .appendingPathComponent("tests/fixtures/remote_replies.txt")
        var out: [String: String] = [:]
        for line in try String(contentsOf: url, encoding: .utf8).split(separator: "\n") where !line.hasPrefix("#") {
            let parts = line.split(separator: "\t", maxSplits: 1).map(String.init)
            if parts.count == 2 { out[parts[0]] = parts[1] }
        }
        return out
    }

    func testGoldenReplies() throws {
        let f = try fixture()
        let idn = try XCTUnwrap(IDN(line: f["*IDN?"]!))
        XCTAssertEqual(idn.hw, "HW4.0")
        XCTAssertEqual(idn.build, [2026, 10, 1, 1])
        let all = try XCTUnwrap(MeterReading(measAll: f["MEAS:ALL?"]!))
        XCTAssertEqual(all.value, "12.345")
        XCTAssertEqual(all.mode, "ACV")
        XCTAssertTrue(all.flags.rel && all.flags.lock)
        XCTAssertEqual(all.flags.hazard, 2)
        XCTAssertEqual(all.stats?.count, 42)
        XCTAssertTrue(all.dmm)
        XCTAssertEqual(all.baseValue!, 12.345, accuracy: 1e-9)
        let m = try XCTUnwrap(Replies.meas(f["MEAS?"]!))
        XCTAssertEqual(m.unit, "V")
        XCTAssertTrue(m.flags.rel && m.flags.lock && !m.flags.hold)
        XCTAssertEqual(Replies.stats(f["MEAS:STAT?"]!)?.avg, "1.500")
        let gen = try XCTUnwrap(GenState(line: f["GEN?"]!))
        XCTAssertEqual(gen.wave, "SINE")
        XCTAssertEqual(gen.ampVolts, 3.3)
        XCTAssertFalse(gen.output)
        let sys = try XCTUnwrap(SystemInfo(line: f["SYS?"]!))
        XCTAssertEqual(sys.batteryPct, 80)
        XCTAssertEqual(sys.renderMs, 12.3)
        XCTAssertEqual(LogState(line: f["LOG?"]!)?.intervalS, 1)
        XCTAssertEqual(ArbState(line: f["ARB?"]!)?.source, "NONE")
        let sort = try XCTUnwrap(SortState(line: f["MEAS:TOL?"]!))
        XCTAssertNil(sort.deviation)
        XCTAssertEqual(sort.verdict, "NONE")
        XCTAssertTrue(isErrorReply(f["BOGUS"]!))
    }

    func testCapabilities() {
        XCTAssertFalse(Capabilities(IDN(line: "OpenScope,F2C23T,HW4.0,v2026.10.1-u7")).u8)
        let c = Capabilities(IDN(line: "OpenScope,F2C23T,HW4.0,v2026.10.1-u10"))
        XCTAssertTrue(c.u8 && c.u9 && c.bootloader)
        XCTAssertFalse(Capabilities(IDN(line: "OpenScope,F2C23T,LT,v2026.10.1-u10")).bootloader)
        XCTAssertNil(IDN(line: "Arduino"))
    }

    func testWaveAndBode() throws {
        let csv = "# sample_ns=20 ch1_mV_div=500 ch2_mV_div=200\nindex,time_us,ch1_mV,ch2_mV\n0,0,100,-5\n1,0.02,120,-4\n"
        let w = try XCTUnwrap(WaveCapture(csv: csv))
        XCTAssertEqual(w.sampleNs, 20)
        XCTAssertEqual(w.vdivMv, [500, 200])
        XCTAssertEqual(w.ch1, [100, 120])
        XCTAssertEqual(w.ch2, [-5, -4])
        let b = try XCTUnwrap(BodePoint.parse(csv: "freq_hz,gain_db,phase_deg\n100,-0.04,-1.1\n5000,-3.01,-45.0\n"))
        XCTAssertEqual(b.count, 2)
        XCTAssertEqual(b[1].db, -3.01)
    }

    func testUnits() {
        XCTAssertEqual(Units.toBase("4.7", "KOHM"), 4700)
        XCTAssertNil(Units.toBase("OPEN", "OHM"))
        XCTAssertEqual(Units.si(0.004712, "V"), "4.712 mV")
        XCTAssertEqual(Units.si(4700, "Ω"), "4.7 kΩ")
        XCTAssertEqual(Units.si(0, "V"), "0 V")
        XCTAssertEqual(Units.si(1e-9 * 4.7, "F"), "4.7 nF")
        XCTAssertEqual(Units.si(25.3, "°C"), "25.3 °C")
        XCTAssertEqual(Units.si(nil, "V"), "—")
        XCTAssertEqual(Units.info("MOHM").factor, 1e6)
    }

    func testCommands() throws {
        XCTAssertThrowsError(try Cmd.check("A\nB"))
        XCTAssertThrowsError(try Cmd.check(String(repeating: "A", count: 96)))
        XCTAssertEqual(try Cmd.check("SYS?"), "SYS?")
        XCTAssertEqual(Cmd.genAmp(1.25), "GEN:AMP 1.2")
        let up = try Cmd.arbUpload(Array(0..<100).map { UInt8($0) })
        XCTAssertEqual(up.first, "ARB:LOAD 100")
        XCTAssertEqual(up.last, "ARB:END")
        XCTAssertEqual(up.count, 5)
        XCTAssertTrue(up[1].hasPrefix("ARB:DATA 000102"))
        XCTAssertTrue(up.allSatisfy { $0.utf8.count <= Cmd.maxLine })
        XCTAssertThrowsError(try Cmd.arbUpload([1]))
    }
}
