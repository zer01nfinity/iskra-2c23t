// LocalAPIServer: port of the API cases in apps/desktop/test/main.test.mjs,
// against a real listener on an ephemeral port.
import Foundation
import XCTest
@testable import OpenScopeCore

final class ServersAPITests: XCTestCase {
    static let snapshot = DeviceSnapshot(
        connected: true,
        idn: IDN(line: "OpenScope,F2C23T,HW4.0,v2026.10.1-u10"),
        reading: MeterReading(value: "12.345", unit: "V", mode: "DCV"),
        readingTime: Date(timeIntervalSince1970: 1),
        system: SystemInfo(loadPct: 30, batteryMv: 3950, batteryPct: 80),
        screen: "DMM")

    func withServer(allowControl: Bool = false,
                    _ body: (URL, String, LocalAPIServer, FakeRunner) async throws -> Void) async throws {
        let runner = FakeRunner()
        let api = LocalAPIServer(getSnapshot: { ServersAPITests.snapshot }, runner: runner)
        let (url, token) = try await api.start(port: 0, allowControl: allowControl)
        XCTAssertTrue(api.isRunning)
        XCTAssertEqual(url.host, "127.0.0.1")
        do {
            try await body(url, token, api, runner)
        } catch {
            api.stop()
            throw error
        }
        api.stop()
        XCTAssertFalse(api.isRunning)
    }

    /// A raw request; returns (status, body) after the server closes.
    func raw(_ url: URL, _ request: String) async throws -> (Int, String) {
        let c = try await TestClient.connect(port: UInt16(url.port ?? 0))
        c.send(request)
        try await c.waitClosed()
        let text = c.text
        let status = text.split(separator: " ").dropFirst().first.flatMap { Int($0) } ?? 0
        let body = text.range(of: "\r\n\r\n").map { String(text[$0.upperBound...]) } ?? ""
        return (status, body)
    }

    func get(_ url: URL, _ path: String) async throws -> (Int, Data, HTTPURLResponse) {
        let (data, resp) = try await URLSession.shared.data(from: url.appendingPathComponent(path))
        let http = try XCTUnwrap(resp as? HTTPURLResponse)
        return (http.statusCode, data, http)
    }

    func post(_ url: URL, _ body: String, token: String?, type: String = "application/json") async throws -> (Int, Data) {
        var req = URLRequest(url: url.appendingPathComponent("api/command"))
        req.httpMethod = "POST"
        req.httpBody = Data(body.utf8)
        req.setValue(type, forHTTPHeaderField: "Content-Type")
        if let token { req.setValue("Bearer \(token)", forHTTPHeaderField: "Authorization") }
        let (data, resp) = try await URLSession.shared.data(for: req)
        return (try XCTUnwrap(resp as? HTTPURLResponse).statusCode, data)
    }

    func testReadingsMetricsEventsHostCheck() async throws {
        try await withServer { url, _, api, _ in
            let (status, data, resp) = try await get(url, "api/reading")
            XCTAssertEqual(status, 200)
            XCTAssertEqual(resp.value(forHTTPHeaderField: "Cache-Control"), "no-store")
            XCTAssertEqual(resp.value(forHTTPHeaderField: "X-Content-Type-Options"), "nosniff")
            let obj = try XCTUnwrap(JSONSerialization.jsonObject(with: data) as? [String: Any])
            XCTAssertEqual(obj["connected"] as? Bool, true)
            let reading = try XCTUnwrap(obj["reading"] as? [String: Any])
            XCTAssertEqual(reading["v"] as? Double, 12.345)
            XCTAssertEqual(reading["t"] as? Int, 1000)

            let (_, stateData, _) = try await get(url, "api/state")
            let state = try XCTUnwrap(JSONSerialization.jsonObject(with: stateData) as? [String: Any])
            XCTAssertEqual(state["screen"] as? String, "DMM")
            XCTAssertEqual((state["idn"] as? [String: Any])?["hw"] as? String, "HW4.0")
            XCTAssertEqual((state["system"] as? [String: Any])?["batteryPct"] as? Int, 80)

            let (mStatus, mData, mResp) = try await get(url, "metrics")
            XCTAssertEqual(mStatus, 200)
            XCTAssertEqual(mResp.value(forHTTPHeaderField: "Content-Type"), "text/plain; version=0.0.4")
            let m = String(decoding: mData, as: UTF8.self)
            XCTAssertTrue(m.contains("openscope_reading{unit=\"V\",mode=\"DCV\"} 12.345"), m)
            XCTAssertTrue(m.contains("openscope_battery_percent 80"), m)

            // a page served from another name that resolves to 127.0.0.1
            let (evil, evilBody) = try await raw(url, "GET /api/state HTTP/1.1\r\nHost: evil.example:80\r\n\r\n")
            XCTAssertEqual(evil, 403)
            XCTAssertEqual(evilBody, #"{"error":"forbidden host"}"#)
            let (noHost, _) = try await raw(url, "GET /api/state HTTP/1.1\r\n\r\n")
            XCTAssertEqual(noHost, 403)
            let (evilSSE, _) = try await raw(url, "GET /api/events HTTP/1.1\r\nHost: evil.example\r\n\r\n")
            XCTAssertEqual(evilSSE, 403)
            let (local, _) = try await raw(url, "GET /api/reading?x=1 HTTP/1.1\r\nHost: LOCALHOST:\(url.port ?? 0)\r\n\r\n")
            XCTAssertEqual(local, 200)
            let (missing, _) = try await raw(url, "GET /nope HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
            XCTAssertEqual(missing, 404)

            // SSE
            let ev = try await TestClient.connect(port: UInt16(url.port ?? 0))
            ev.send("GET /api/events HTTP/1.1\r\nHost: 127.0.0.1\r\nAccept: text/event-stream\r\n\r\n")
            let head = try await ev.waitFor { String(decoding: $0, as: UTF8.self).contains(": openscope\n\n") }
            XCTAssertTrue(String(decoding: head, as: UTF8.self).hasPrefix("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream"))
            try await waitUntil(2, "SSE client") { api.eventClientCount == 1 }
            ev.reset()
            api.broadcast(MeterReading(value: "1.5", unit: "V", mode: "DCV"), at: Date(timeIntervalSince1970: 2))
            let event = try await ev.waitFor { String(decoding: $0, as: UTF8.self).hasSuffix("\n\n") }
            let text = String(decoding: event, as: UTF8.self)
            XCTAssertTrue(text.hasPrefix("event: reading\ndata: {"), text)
            XCTAssertTrue(text.contains(#""v":1.5"#), text)
            ev.close()
            try await waitUntil(2, "SSE client gone") { api.eventClientCount == 0 }

            // stop() ends open streams
            let ev2 = try await TestClient.connect(port: UInt16(url.port ?? 0))
            ev2.send("GET /api/events HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
            _ = try await ev2.waitFor { !$0.isEmpty }
            api.stop()
            try await ev2.waitClosed()
        }
    }

    func testCommandsNeedControlAndToken() async throws {
        try await withServer { url, token, _, runner in
            let (status, data) = try await post(url, #"{"command":"KEY OK"}"#, token: token)
            XCTAssertEqual(status, 403)
            XCTAssertEqual(String(decoding: data, as: UTF8.self), #"{"error":"control is disabled in the app"}"#)
            XCTAssertTrue(runner.commands.isEmpty)
        }
        try await withServer(allowControl: true) { url, token, _, runner in
            XCTAssertEqual(token.count, 32)
            let s1 = try await post(url, #"{"command":"MEAS:MODE DCV"}"#, token: "wrong").0
            XCTAssertEqual(s1, 401)
            let s2 = try await post(url, #"{"command":"MEAS:MODE DCV"}"#, token: nil).0
            XCTAssertEqual(s2, 401)
            let s3 = try await post(url, #"{"command":"MEAS:MODE DCV"}"#, token: token, type: "text/plain").0
            XCTAssertEqual(s3, 415)
            let s4 = try await post(url, #"{"command":"A\nB"}"#, token: token).0
            XCTAssertEqual(s4, 400)
            let s5 = try await post(url, #"{"command":"   "}"#, token: token).0
            XCTAssertEqual(s5, 400)
            let s6 = try await post(url, #"{"command":"\#(String(repeating: "X", count: 96))"}"#, token: token).0
            XCTAssertEqual(s6, 400)
            let s7 = try await post(url, "{not json", token: token).0
            XCTAssertEqual(s7, 400)
            let s8 = try await post(url, #"{"command":"BOOTLOADER CONFIRM"}"#, token: token).0
            XCTAssertEqual(s8, 403)
            let s9 = try await post(url, #"{"command":" bootloader"}"#, token: token).0
            XCTAssertEqual(s9, 403)
            let (ok, body) = try await post(url, #"{"command":"MEAS:MODE DCV"}"#, token: token)
            XCTAssertEqual(ok, 200)
            XCTAssertEqual(String(decoding: body, as: UTF8.self), #"{"reply":"OK"}"#)
            XCTAssertEqual(runner.commands, ["MEAS:MODE DCV"])
        }
    }

    func testDeviceErrorsAre502() async throws {
        let runner = FakeRunner { _ in .fail("unknown mode") }
        let api = LocalAPIServer(getSnapshot: { DeviceSnapshot() }, runner: runner)
        let (url, token) = try await api.start(port: 0, allowControl: true)
        defer { api.stop() }
        let (status, data) = try await post(url, #"{"command":"MEAS:MODE XYZ"}"#, token: token)
        XCTAssertEqual(status, 502)
        XCTAssertEqual(String(decoding: data, as: UTF8.self), #"{"error":"unknown mode"}"#)
    }

    func testMalformedAndOversizedRequests() async throws {
        try await withServer(allowControl: true) { url, token, api, runner in
            let s10 = try await raw(url, "garbage\r\n\r\n").0
            XCTAssertEqual(s10, 400)
            let s11 = try await raw(url, "GET / HTTP/2.0\r\nHost: 127.0.0.1\r\n\r\n").0
            XCTAssertEqual(s11, 505)
            let big = String(repeating: "a", count: 5000)
            let (tooBig, _) = try await raw(url, "POST /api/command HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer \(token)\r\n"
                                                + "Content-Type: application/json\r\nContent-Length: \(big.count)\r\n\r\n\(big)")
            XCTAssertEqual(tooBig, 413)
            let (chunked, _) = try await raw(url, "POST /api/command HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n")
            XCTAssertEqual(chunked, 411)
            let (huge, _) = try await raw(url, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nX: \(String(repeating: "b", count: 20000))")
            XCTAssertEqual(huge, 431)
            let s12 = try await raw(url, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nBad Header: x\r\n\r\n").0
            XCTAssertEqual(s12, 400)
            // a body that arrives in pieces, after 100 Continue
            let c = try await TestClient.connect(port: UInt16(url.port ?? 0))
            let json = #"{"command":"MEAS?"}"#
            c.send("POST /api/command HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer \(token)\r\n"
                   + "Content-Type: application/json\r\nExpect: 100-continue\r\nContent-Length: \(json.utf8.count)\r\n\r\n")
            _ = try await c.waitFor { String(decoding: $0, as: UTF8.self).hasPrefix("HTTP/1.1 100 Continue\r\n\r\n") }
            c.send(String(json.prefix(5)))
            try await Task.sleep(nanoseconds: 20_000_000)
            c.send(String(json.dropFirst(5)))
            try await c.waitClosed()
            XCTAssertTrue(c.text.contains("HTTP/1.1 200 OK"), c.text)
            XCTAssertEqual(runner.commands, ["MEAS?"])
            XCTAssertTrue(api.isRunning)   // still serving
            let s13 = try await get(url, "").0
            XCTAssertEqual(s13, 200)
        }
    }

    func testRestartGivesNewTokenAndBusyPortFails() async throws {
        let api = LocalAPIServer(getSnapshot: { DeviceSnapshot() }, runner: FakeRunner())
        let first = try await api.start(port: 0)
        let second = try await api.start(port: 0)
        XCTAssertNotEqual(first.token, second.token)
        let other = LocalAPIServer(getSnapshot: { DeviceSnapshot() }, runner: FakeRunner())
        do {
            _ = try await other.start(port: UInt16(second.url.port ?? 0))
            XCTFail("port in use")
        } catch {
            XCTAssertTrue(error is ServerError, "\(error)")
        }
        XCTAssertFalse(other.isRunning)
        api.stop()
    }

    func testMetricsWithoutReading() {
        XCTAssertEqual(LocalAPIServer.metrics(DeviceSnapshot(connected: false)),
                       "# HELP openscope_connected 1 when the meter is connected.\n# TYPE openscope_connected gauge\nopenscope_connected 0\n")
        let m = LocalAPIServer.metrics(Self.snapshot)
        XCTAssertTrue(m.hasSuffix("openscope_battery_volts 3.95\n# TYPE openscope_cpu_load_percent gauge\nopenscope_cpu_load_percent 30\n"), m)
        // OPEN / OL: no reading sample
        var open = Self.snapshot
        open.reading = MeterReading(value: "OL", unit: "OHM", mode: "RES")
        XCTAssertFalse(LocalAPIServer.metrics(open).contains("openscope_reading{"))
        // label escaping
        var odd = Self.snapshot
        odd.reading = MeterReading(value: "1", unit: "V", mode: "A\"B\\C\nD")
        XCTAssertTrue(LocalAPIServer.metrics(odd).contains(#"mode="A\"B\\C D"} 1"#))
    }

    func testPureHelpers() {
        for ok in ["localhost", "127.0.0.1", "[::1]", "LOCALHOST:8080", "127.0.0.1:1"] {
            XCTAssertTrue(LocalAPIServer.isLocalHost(ok), ok)
        }
        for bad in [nil, "", "evil.example", "127.0.0.1.evil.example", "localhost:", "localhost:80x", "127.0.0.2"] {
            XCTAssertFalse(LocalAPIServer.isLocalHost(bad), bad ?? "nil")
        }
        XCTAssertTrue(LocalAPIServer.constantTimeEqual("abc", "abc"))
        XCTAssertFalse(LocalAPIServer.constantTimeEqual("abc", "abd"))
        XCTAssertFalse(LocalAPIServer.constantTimeEqual("abc", "abcd"))
        let t = LocalAPIServer.makeToken()
        XCTAssertEqual(t.count, 32)
        XCTAssertTrue(t.allSatisfy(\.isHexDigit))
        XCTAssertNotEqual(t, LocalAPIServer.makeToken())
        XCTAssertEqual(LocalAPIServer.promNumber(80), "80")
        XCTAssertEqual(LocalAPIServer.promNumber(-0.5), "-0.5")
        XCTAssertEqual(LocalAPIServer.promNumber(.infinity), "+Inf")
    }

    func testParser() {
        let req = Data("GET /a/b?x=1 HTTP/1.1\r\nHost: localhost\r\nX-A:  v \r\n\r\n".utf8)
        guard case .complete(let r) = HTTPRequestParser.parse(req) else { return XCTFail() }
        XCTAssertEqual(r.path, "/a/b")
        XCTAssertEqual(r.header("x-a"), "v")
        XCTAssertEqual(r.header("HOST"), "localhost")
        XCTAssertEqual(HTTPRequestParser.parse(Data("GET / HTTP/1.1\r\nHost: x\r\n".utf8)), .incomplete(expectContinue: false))
        XCTAssertEqual(HTTPRequestParser.parse(Data("POST / HTTP/1.1\r\nContent-Length: 4\r\n\r\nab".utf8)),
                       .incomplete(expectContinue: false))
        guard case .complete(let p) = HTTPRequestParser.parse(Data("POST / HTTP/1.1\r\nContent-Length: 4\r\n\r\nabcdEXTRA".utf8))
        else { return XCTFail() }
        XCTAssertEqual(p.body, Data("abcd".utf8))
        XCTAssertEqual(HTTPRequestParser.parse(Data("POST / HTTP/1.1\r\nContent-Length: -1\r\n\r\n".utf8)),
                       .failure(status: 400, message: "bad Content-Length"))
        XCTAssertEqual(HTTPRequestParser.path(of: "http://localhost:1/x/y?z"), "/x/y")
    }
}
