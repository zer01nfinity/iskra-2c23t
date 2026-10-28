// Test doubles for the server tests: a socket client that collects what it
// receives, a scripted CommandRunner, and polling helpers.
import Foundation
import Network
import XCTest
@testable import OpenScopeCore

struct TestTimeout: Error, CustomStringConvertible {
    var description: String
}

/// Polls `condition` every 5 ms until it holds or `seconds` pass.
func waitUntil(_ seconds: Double = 3, _ what: String = "condition",
               _ condition: @Sendable () async -> Bool) async throws {
    let end = Date().addingTimeInterval(seconds)
    while !(await condition()) {
        if Date() > end { throw TestTimeout(description: "timeout waiting for \(what)") }
        try await Task.sleep(nanoseconds: 5_000_000)
    }
}

/// A TCP client on 127.0.0.1 that collects every byte it receives.
final class TestClient: @unchecked Sendable {
    let connection: NWConnection
    private let lock = NSLock()
    private var buffer = Data()
    private var isClosed = false
    private let queue = DispatchQueue(label: "TestClient")

    private init(_ c: NWConnection) { connection = c }

    static func connect(port: UInt16) async throws -> TestClient {
        let tcp = NWProtocolTCP.Options()
        tcp.noDelay = true
        let c = NWConnection(host: "127.0.0.1", port: NWEndpoint.Port(rawValue: port) ?? .any,
                             using: NWParameters(tls: nil, tcp: tcp))
        let client = TestClient(c)
        final class Once: @unchecked Sendable { var done = false }
        let once = Once()
        try await withCheckedThrowingContinuation { (cont: CheckedContinuation<Void, Error>) in
            c.stateUpdateHandler = { state in
                switch state {
                case .ready:
                    if !once.done { once.done = true; cont.resume() }
                case .failed(let e), .waiting(let e):
                    if !once.done { once.done = true; cont.resume(throwing: e) }
                    client.markClosed()
                case .cancelled:
                    if !once.done { once.done = true; cont.resume(throwing: TestTimeout(description: "cancelled")) }
                    client.markClosed()
                default: break
                }
            }
            c.start(queue: client.queue)
        }
        client.receive()
        return client
    }

    private func markClosed() { lock.withLock { isClosed = true } }

    private func receive() {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 1 << 20) { [weak self] data, _, done, error in
            guard let self else { return }
            if let data { self.lock.withLock { self.buffer.append(data) } }
            if done || error != nil { self.markClosed() } else { self.receive() }
        }
    }

    var data: Data { lock.withLock { buffer } }
    var text: String { String(decoding: data, as: UTF8.self) }
    var closed: Bool { lock.withLock { isClosed } }
    func reset() { lock.withLock { buffer = Data() } }

    func send(_ s: String) { send(Data(s.utf8)) }
    func send(_ d: Data) { connection.send(content: d, completion: .contentProcessed { _ in }) }

    func waitFor(_ seconds: Double = 2, _ predicate: @escaping @Sendable (Data) -> Bool) async throws -> Data {
        do {
            try await waitUntil(seconds, "data") { predicate(self.data) }
        } catch {
            throw TestTimeout(description: "timeout, got \(String(decoding: data, as: UTF8.self).debugDescription)")
        }
        return data
    }

    /// The first `n` complete lines.
    func lines(_ n: Int) async throws -> [String] {
        let d = try await waitFor { String(decoding: $0, as: UTF8.self).split(separator: "\n", omittingEmptySubsequences: false).count > n }
        return Array(String(decoding: d, as: UTF8.self).split(separator: "\n", omittingEmptySubsequences: false)
            .prefix(n).map(String.init))
    }

    func waitClosed(_ seconds: Double = 2) async throws {
        try await waitUntil(seconds, "close") { self.closed }
    }

    func close() { connection.cancel() }
}

/// A CommandRunner scripted by a closure; records the commands and the
/// largest number running at once.
final class FakeRunner: CommandRunner, @unchecked Sendable {
    enum Reply { case text(String), bytes(Data), fail(String) }

    private let lock = NSLock()
    private var _seen: [(String, Bool)] = []
    private var inFlight = 0
    private var _maxInFlight = 0
    let delay: UInt64
    let script: @Sendable (String) -> Reply

    init(delayMs: UInt64 = 0, _ script: @escaping @Sendable (String) -> Reply = { _ in .text("OK") }) {
        delay = delayMs * 1_000_000
        self.script = script
    }

    var seen: [(command: String, binary: Bool)] { lock.withLock { _seen.map { ($0.0, $0.1) } } }
    var commands: [String] { seen.map(\.command) }
    var maxInFlight: Int { lock.withLock { _maxInFlight } }

    private func run(_ text: String, binary: Bool) async throws -> Reply {
        lock.withLock {
            _seen.append((text, binary))
            inFlight += 1
            _maxInFlight = max(_maxInFlight, inFlight)
        }
        if delay > 0 { try? await Task.sleep(nanoseconds: delay) }
        lock.withLock { inFlight -= 1 }
        return script(text)
    }

    func command(_ text: String) async throws -> String {
        switch try await run(text, binary: false) {
        case .text(let s): return s
        case .bytes(let d): return String(decoding: d, as: UTF8.self)
        case .fail(let e): throw MeterError.device(e)
        }
    }

    func block(_ text: String) async throws -> Data {
        switch try await run(text, binary: true) {
        case .text(let s): return Data(s.utf8)
        case .bytes(let d): return d
        case .fail(let e): throw MeterError.device(e)
        }
    }
}

final class ServersSupportTests: XCTestCase {
    func testSerialGateRunsOneAtATimeInOrder() async throws {
        let gate = SerialGate()
        let runner = FakeRunner(delayMs: 2)
        try await withThrowingTaskGroup(of: Void.self) { group in
            for i in 0..<20 {
                group.addTask { _ = try await gate.run { try await runner.command("C\(i)") } }
            }
            try await group.waitForAll()
        }
        XCTAssertEqual(runner.maxInFlight, 1)
        XCTAssertEqual(runner.commands.count, 20)
    }

    func testReadingPayloadJSON() throws {
        let r = MeterReading(value: "4.683", unit: "KOHM", mode: "RES", flags: MeterFlags(hold: true))
        let p = ReadingPayload(r, time: Date(timeIntervalSince1970: 1.5))
        XCTAssertEqual(p.t, 1500)
        XCTAssertEqual(p.base, "Ω")
        XCTAssertEqual(p.v ?? 0, 4683, accuracy: 1e-9)
        let open = ReadingPayload(MeterReading(value: "OL", unit: "OHM", mode: "RES"), time: Date(timeIntervalSince1970: 0))
        let json = jsonString(open)
        XCTAssertTrue(json.contains("\"v\":null"), json)
        XCTAssertEqual(json, #"{"base":"Ω","dmm":true,"flags":{"hazard":0,"hold":false,"lock":false,"rel":false},"mode":"RES","t":0,"unit":"OHM","v":null,"value":"OL"}"#)
        // round trip
        XCTAssertEqual(try JSONDecoder().decode(ReadingPayload.self, from: jsonData(p)), p)
    }
}
