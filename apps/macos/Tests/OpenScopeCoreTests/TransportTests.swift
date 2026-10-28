import XCTest
@testable import OpenScopeCore

/// A scripted transport: replies are queued by the test, writes are recorded.
final class FakeTransport: ByteTransport, @unchecked Sendable {
    var written: [String] = []
    var reply: ((String) -> [Data])?
    private var onData: (@Sendable (Data) -> Void)?
    private var onClose: (@Sendable () -> Void)?
    private let lock = NSLock()

    func start(onData: @escaping @Sendable (Data) -> Void, onClose: @escaping @Sendable () -> Void) throws {
        self.onData = onData
        self.onClose = onClose
    }

    func write(_ data: Data) throws {
        let text = String(decoding: data, as: UTF8.self).trimmingCharacters(in: .newlines)
        lock.lock()
        written.append(text)
        let chunks = reply?(text) ?? []
        lock.unlock()
        for c in chunks { push(c) }
    }

    func push(_ data: Data) { onData?(data) }
    func push(_ text: String) { push(Data(text.utf8)) }
    func drop() { onClose?() }
    func close() {}
}

final class TransportTests: XCTestCase {
    func testFrameDecoderLinesAndBlocks() {
        var d = FrameDecoder()
        d.push(Array("OK\r\nNE".utf8))
        XCTAssertEqual(d.takeLine(), "OK")
        XCTAssertNil(d.takeLine())
        d.push(Array("XT\n".utf8))
        XCTAssertEqual(d.takeLine(), "NEXT")
        // a block arriving in pieces, at every split point
        let block = Array("#15hello\n".utf8)
        for cut in 0..<block.count {
            var e = FrameDecoder()
            e.push(block[..<cut])
            if cut < block.count { XCTAssertNil(e.takeBlock()) }
            e.push(block[cut...])
            XCTAssertEqual(try? e.takeBlock()?.get(), Data("hello".utf8))
        }
        var f = FrameDecoder()
        f.push(Array("ERR no frame\n".utf8))
        if case .failure(let e)? = f.takeBlock() {
            XCTAssertEqual(e, .textInsteadOfBlock("ERR no frame"))
        } else {
            XCTFail("an error line instead of a block")
        }
        var g = FrameDecoder()
        g.push(Array("#x12".utf8))
        if case .failure(.malformedHeader)? = g.takeBlock() {} else { XCTFail("malformed header") }
        XCTAssertEqual(g.count, 0)
    }

    func testRLERoundTripAndCorruption() throws {
        var px: [UInt16] = Array(repeating: 0xF800, count: 300) + (0..<200).map { UInt16($0 * 7) }
        px += Array(repeating: 0x001F, count: 500 - 0)
        let w = 50, h = px.count / 50
        px = Array(px.prefix(w * h))
        let data = ScreenImage.encodeRLE565(width: w, height: h, pixels565: px)
        let img = try ScreenImage.decodeRLE565(data)
        XCTAssertEqual(img.width, w)
        XCTAssertEqual(img.height, h)
        XCTAssertEqual(Array(img.pixels[0..<4]), [255, 0, 0, 255])
        XCTAssertThrowsError(try ScreenImage.decodeRLE565(data.dropLast(3)))
        XCTAssertThrowsError(try ScreenImage.decodeRLE565(Data("BM".utf8) + data.dropFirst(2)))
        let bmp = try ScreenImage.decodeBMP(DemoFirmware.demoBmp())
        XCTAssertEqual(bmp.width, 320)
        XCTAssertEqual(bmp.height, 240)
    }

    func testLinkRepliesStreamAndBlocks() async throws {
        let t = FakeTransport()
        t.reply = { cmd in
            switch cmd {
            case "*IDN?": return [Data("OpenScope,F2C23T,HW4.0,v2026.10.1-u10\n".utf8)]
            case "SYS?": return [Data("=1;V;DCV;;;;;;0;DMM\nLOAD=1".utf8), Data(" PEAK=2\n".utf8)]
            case "WAVE?": return [Data("=2;V;DCV;;;;;;0;DMM\n#13ab".utf8), Data("c\n".utf8)]
            case "BODE?": return [Data("ERR no Bode results\n".utf8)]
            default: return [Data("ERR unknown command, try HELP\n".utf8)]
            }
        }
        let streamed = Locked<[String]>([])
        let link = Link(transport: t)
        try await link.open(stream: { line in streamed.mutate { arr in arr.append("\(arr.count):\(line)") } })
        let sys = try await link.command("SYS?")
        XCTAssertEqual(sys, "LOAD=1 PEAK=2")
        XCTAssertEqual(t.written.first, "*IDN?")   // resync before the first command
        let wave = try await link.block("WAVE?")
        XCTAssertEqual(wave, Data("abc".utf8))
        do {
            _ = try await link.block("BODE?")
            XCTFail("error line instead of a block")
        } catch let e as FrameError {
            XCTAssertEqual(e, .textInsteadOfBlock("ERR no Bode results"))
        }
        XCTAssertEqual(streamed.value, ["0:1;V;DCV;;;;;;0;DMM", "1:2;V;DCV;;;;;;0;DMM"])
        XCTAssertThrowsError(try Cmd.check("A\nB"))
    }

    func testLinkTimeoutThenResync() async throws {
        let t = FakeTransport()
        var late = false
        t.reply = { cmd in
            if cmd == "*IDN?" { return [Data("OpenScope,F2C23T,HW4.0,v2026.10.1-u10\n".utf8)] }
            if cmd == "SLOW?" { late = true; return [] }   // no answer in time
            if cmd == "SCREEN?" { return [Data("DMM\n".utf8)] }
            return []
        }
        let link = Link(transport: t, options: LinkOptions(lineTimeout: .milliseconds(120), quiet: .milliseconds(30)))
        try await link.open()
        do {
            _ = try await link.command("SLOW?")
            XCTFail("expected a timeout")
        } catch LinkError.timeout {}
        XCTAssertTrue(late)
        t.push("1.234\n")   // the late answer must not be taken for the next reply
        try await Task.sleep(for: .milliseconds(80))
        let s = try await link.command("SCREEN?")
        XCTAssertEqual(s, "DMM")
        XCTAssertEqual(t.written.filter { $0 == "*IDN?" }.count, 2)
    }

    func testLinkClosedFailsPendingCommand() async throws {
        let t = FakeTransport()
        t.reply = { cmd in cmd == "*IDN?" ? [Data("OpenScope,F2C23T,HW4.0,v2026.10.1-u10\n".utf8)] : [] }
        let link = Link(transport: t)
        let closed = Locked(false)
        try await link.open(closed: { closed.mutate { $0 = true } })
        _ = try await link.resync()
        async let pending: String = link.command("SYS?")
        try await Task.sleep(for: .milliseconds(30))
        t.drop()
        do {
            _ = try await pending
            XCTFail("expected closed")
        } catch LinkError.closed {}
        try await Task.sleep(for: .milliseconds(20))
        XCTAssertTrue(closed.value)
    }

    @MainActor
    func testSessionWithDemoMeter() async throws {
        let session = MeterSession(demo: true)
        let ok = await session.connect()
        XCTAssertTrue(ok)
        XCTAssertEqual(session.state, .on)
        XCTAssertTrue(session.caps.u9)
        XCTAssertTrue(session.streaming)
        let got = expectation(description: "streamed reading")
        session.onReading = { r, _ in
            if r.mode == "DCV" { got.fulfill(); session.onReading = nil }
        }
        await fulfillment(of: [got], timeout: 3)
        XCTAssertEqual(session.reading?.unit, "V")
        try await session.send(Cmd.setScreen("SCOPE"))
        let w = try await session.wave()
        XCTAssertEqual(w.capture.ch1.count, 2048)
        let shot = try await session.screenshot()
        XCTAssertEqual(shot.width, 320)
        let gen = try await session.gen()
        XCTAssertEqual(gen?.wave, "SINE")
        let saved = try await session.uploadArb((0..<64).map { UInt8($0 * 4) }, save: true)
        XCTAssertEqual(saved, "ARB_01.CSV")
        do {
            try await session.send("BOGUS")
            XCTFail("ERR must throw")
        } catch MeterError.device(let text) {
            XCTAssertEqual(text, "unknown command, try HELP")
        }
        await session.disconnect()
        XCTAssertEqual(session.state, .off)
    }
}

/// Small lock-protected box for values written from @Sendable callbacks.
final class Locked<T>: @unchecked Sendable {
    private let lock = NSLock()
    private var _value: T
    init(_ v: T) { _value = v }
    var value: T { lock.lock(); defer { lock.unlock() }; return _value }
    func mutate(_ f: (inout T) -> Void) { lock.lock(); f(&_value); lock.unlock() }
}
