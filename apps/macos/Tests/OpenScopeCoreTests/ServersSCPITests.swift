// SCPIServer: port of the SCPI cases in apps/desktop/test/net.test.mjs.
import Foundation
import XCTest
@testable import OpenScopeCore

final class ServersSCPITests: XCTestCase {
    func testQueriesSetCommandsErrorsBlocks() async throws {
        let runner = FakeRunner(delayMs: 5) { c in
            switch c {
            case "*IDN?": return .text("OpenScope,F2C23T,HW4.0,v2026.10.1-u9")
            case "MEAS?": return .text("12.345 V DCV")
            case "WAVE?": return .bytes(Data([65, 10, 66]))
            case "MEAS:MODE XYZ": return .fail("unknown mode")
            case "BODE?": return .fail("no Bode sweep yet")
            case "MULTI?": return .text("a\r\nb")
            default: return .text("OK")
            }
        }
        let scpi = SCPIServer(runner: runner)
        let info = try await scpi.start(port: 0)
        XCTAssertEqual(info.host, "127.0.0.1")
        XCTAssertTrue(scpi.isRunning)
        do {
            let a = try await TestClient.connect(port: info.port)
            a.send("*IDN?\nMEAS:MODE DCV\nMEAS?;SYST:ERR?\r\n")
            let first = try await a.lines(3)
            XCTAssertEqual(first, ["OpenScope,F2C23T,HW4.0,v2026.10.1-u9", "12.345 V DCV", "0,\"No error\""])
            a.reset()
            a.send("MEAS:MODE XYZ\nSYST:ERR?\nSYST:ERR?\nBODE?\n*OPC?\n")
            let second = try await a.lines(4)
            XCTAssertEqual(second, ["-200,\"unknown mode\"", "0,\"No error\"", "ERR no Bode sweep yet", "1"])
            a.reset()
            a.send("WAVE?\n")
            let blk = try await a.waitFor { $0.count >= 7 }
            XCTAssertEqual([UInt8](blk), [UInt8]("#13A\nB\n".utf8))
            a.reset()
            a.send("MULTI?\n")
            let multi = try await a.lines(1)
            XCTAssertEqual(multi, ["a b"])
            a.reset()
            a.send("*CLS\nBOOTLOADER CONFIRM\nSYST:ERR?\n")
            let boot = try await a.lines(1)
            XCTAssertTrue(boot[0].hasPrefix("-221,"), boot[0])
            XCTAssertFalse(runner.commands.contains { $0.hasPrefix("BOOTLOADER") })
            a.reset()
            a.send("bootloader?\n")
            let bootQ = try await a.lines(1)
            XCTAssertEqual(bootQ, ["ERR not allowed"])

            // two clients share one device: never two commands at once
            let b = try await TestClient.connect(port: info.port)
            a.reset()
            a.send("MEAS?\nMEAS?\n")
            b.send("*IDN?\nMEAS?\n")
            _ = try await a.lines(2)
            _ = try await b.lines(2)
            XCTAssertEqual(runner.maxInFlight, 1)
            XCTAssertEqual(runner.seen.first { $0.command == "WAVE?" }?.binary, true)
            XCTAssertEqual(runner.seen.first { $0.command == "MEAS?" }?.binary, false)
            XCTAssertEqual(scpi.clientCount, 2)
            a.close()
            b.close()
            try await waitUntil(2, "clients gone") { scpi.clientCount == 0 }
        } catch {
            scpi.stop()
            throw error
        }
        scpi.stop()
        XCTAssertFalse(scpi.isRunning)
    }

    func testLongLinesClientLimitBlocks() async throws {
        let runner = FakeRunner()
        let scpi = SCPIServer(runner: runner, maxClients: 1)
        let info = try await scpi.start(port: 0)
        defer { scpi.stop() }
        let a = try await TestClient.connect(port: info.port)
        a.send("MEAS:\(String(repeating: "X", count: 120))?\n")
        let long = try await a.lines(1)
        XCTAssertEqual(long, ["ERR bad command"])
        let b = try await TestClient.connect(port: info.port)
        let refused = try await b.lines(1)
        XCTAssertTrue(refused[0].contains("too many clients"))
        try await b.waitClosed()
        // control characters and an endless line without a line end
        a.reset()
        a.send("*CLS\nMEAS:MODE\u{01}DCV\n")
        try await Task.sleep(nanoseconds: 50_000_000)
        a.send(String(repeating: "Y", count: 5000))
        try await Task.sleep(nanoseconds: 100_000_000)   // the overflow is seen before the line end arrives
        a.send("\nSYST:ERR?\nSYST:ERR?\nSYST:ERR?\n")
        let errs = try await a.lines(3)
        XCTAssertEqual(errs, ["-112,\"command too long or not printable\"", "-112,\"line too long\"", "0,\"No error\""])
        XCTAssertTrue(runner.commands.isEmpty)
        a.close()
        XCTAssertEqual([UInt8](SCPIServer.ieeeBlock(Data(count: 12)).prefix(4)), [UInt8]("#212".utf8))
        XCTAssertEqual(SCPIServer.ieeeBlock(Data()), Data("#10\n".utf8))
    }

    func testErrorQueueIsBoundedAndInputEndFlushesReplies() async throws {
        let runner = FakeRunner(delayMs: 20) { c in c == "MEAS?" ? .text("1 V DCV") : .fail("e\"\(c)") }
        let scpi = SCPIServer(runner: runner)
        let info = try await scpi.start(port: 0)
        defer { scpi.stop() }
        let a = try await TestClient.connect(port: info.port)
        a.send((0..<25).map { "S\($0)" }.joined(separator: ";") + "\nSYST:ERR?\n")
        let first = try await a.lines(1)
        XCTAssertEqual(first, ["-200,\"e'S5\""])   // the oldest 5 were dropped
        a.reset()
        // half-close after a slow query: the reply still comes, then the server closes
        a.send("MEAS?\n")
        a.connection.send(content: nil, contentContext: .finalMessage, isComplete: true, completion: .contentProcessed { _ in })
        let reply = try await a.lines(1)
        XCTAssertEqual(reply, ["1 V DCV"])
        try await a.waitClosed()
    }

    func testHelpers() {
        XCTAssertTrue(SCPIServer.isBlockQuery("wave?"))
        XCTAssertTrue(SCPIServer.isBlockQuery("SCREENSHOT:RLE?"))
        XCTAssertFalse(SCPIServer.isBlockQuery("WAVE? 1"))
        XCTAssertFalse(SCPIServer.isBlockQuery("MEAS?"))
        var buf = Data("A\r\nB;C\nrest".utf8)
        XCTAssertEqual(SCPIServer.takeLines(&buf), ["A", "", "B;C"])
        XCTAssertEqual(buf, Data("rest".utf8))
        XCTAssertEqual(SCPIServer.oneLine("a\r\nb\n\nc\rd"), "a b c d")
        XCTAssertEqual(SCPIServer.errorEntry(-200, "say \"hi\""), "-200,\"say 'hi'\"")
    }

    func testNetworkModeAndStopDisconnects() async throws {
        let scpi = SCPIServer(runner: FakeRunner())
        let info = try await scpi.start(port: 0, network: true)
        XCTAssertEqual(info.host, "0.0.0.0")
        let a = try await TestClient.connect(port: info.port)
        a.send("*OPC?\n")
        let opc = try await a.lines(1)
        XCTAssertEqual(opc, ["1"])
        scpi.stop()
        try await a.waitClosed()
        XCTAssertEqual(scpi.clientCount, 0)
    }
}
