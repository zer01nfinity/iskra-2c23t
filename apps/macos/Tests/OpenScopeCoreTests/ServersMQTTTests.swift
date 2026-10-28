// MQTTPublisher: byte-exact packet tests and a fake broker, ported from
// apps/desktop/test/net.test.mjs.
import Foundation
import Network
import XCTest
@testable import OpenScopeCore

/// A tiny broker: accepts CONNECT (or refuses with `code`), records PUBLISHes.
final class FakeBroker: @unchecked Sendable {
    struct Connect: Equatable { var flags: UInt8; var clientId: String; var keepalive: Int }
    struct Publish: Equatable { var topic: String; var payload: String; var retain: Bool }

    private let lock = NSLock()
    private let queue = DispatchQueue(label: "FakeBroker")
    private let listener: NWListener
    private let code: UInt8
    private var _connects: [Connect] = []
    private var _publishes: [Publish] = []
    private var _pings = 0
    private var _disconnected = false
    private var sockets: [NWConnection] = []
    private(set) var port: UInt16 = 0

    var connects: [Connect] { lock.withLock { _connects } }
    var publishes: [Publish] { lock.withLock { _publishes } }
    var disconnected: Bool { lock.withLock { _disconnected } }

    init(code: UInt8 = 0) async throws {
        self.code = code
        let params = NWParameters.tcp
        params.requiredLocalEndpoint = .hostPort(host: "127.0.0.1", port: .any)
        listener = try NWListener(using: params)
        listener.newConnectionHandler = { [weak self] c in self?.accept(c) }
        port = try await startListener(listener, queue: queue) { _ in }
    }

    /// Drops the first connection, like a broker restart.
    func dropFirst() { lock.withLock { sockets.first }?.cancel() }

    func close() {
        listener.cancel()
        for s in lock.withLock({ sockets }) { s.cancel() }
    }

    private func accept(_ c: NWConnection) {
        lock.withLock { sockets.append(c) }
        c.start(queue: queue)
        receive(c, Data())
    }

    private func receive(_ c: NWConnection, _ buf: Data) {
        c.receive(minimumIncompleteLength: 1, maximumLength: 65536) { [weak self] data, _, done, error in
            guard let self else { return }
            var all = buf
            if let data { all.append(data) }
            let (packets, rest, _) = MQTTPacket.parse(all)
            for p in packets { self.handle(p, on: c) }
            if done || error != nil { return }
            self.receive(c, rest)
        }
    }

    private func handle(_ p: MQTTFrame, on c: NWConnection) {
        let b = [UInt8](p.body)
        switch p.type {
        case 1:
            let idLen = Int(b[10]) << 8 | Int(b[11])
            lock.withLock {
                _connects.append(Connect(flags: b[7], clientId: String(decoding: b[12..<(12 + idLen)], as: UTF8.self),
                                         keepalive: Int(b[8]) << 8 | Int(b[9])))
            }
            c.send(content: Data([0x20, 0x02, 0x00, code]), completion: .contentProcessed { _ in })
        case 3:
            let tl = Int(b[0]) << 8 | Int(b[1])
            lock.withLock {
                _publishes.append(Publish(topic: String(decoding: b[2..<(2 + tl)], as: UTF8.self),
                                          payload: String(decoding: b[(2 + tl)...], as: UTF8.self),
                                          retain: p.flags & 1 == 1))
            }
        case 12:
            lock.withLock { _pings += 1 }
            c.send(content: Data([0xD0, 0x00]), completion: .contentProcessed { _ in })
        case 14:
            lock.withLock { _disconnected = true }
        default:
            break
        }
    }
}

/// Collects the states `onChange` reports.
final class StateLog: @unchecked Sendable {
    private let lock = NSLock()
    private var states: [MQTTStatus.State] = []
    func append(_ s: MQTTStatus.State) { lock.withLock { states.append(s) } }
    var all: [MQTTStatus.State] { lock.withLock { states } }
}

final class ServersMQTTTests: XCTestCase {
    func testPackets() throws {
        XCTAssertEqual(try MQTTPacket.remainingLength(0), [0])
        XCTAssertEqual(try MQTTPacket.remainingLength(127), [127])
        XCTAssertEqual(try MQTTPacket.remainingLength(128), [0x80, 0x01])
        XCTAssertEqual(try MQTTPacket.remainingLength(16383), [0xFF, 0x7F])
        XCTAssertEqual(try MQTTPacket.remainingLength(2_097_152), [0x80, 0x80, 0x80, 0x01])
        XCTAssertEqual(try MQTTPacket.remainingLength(268_435_455), [0xFF, 0xFF, 0xFF, 0x7F])
        XCTAssertThrowsError(try MQTTPacket.remainingLength(268_435_456))

        let c = [UInt8](try MQTTPacket.connect(clientId: "ab", username: "u", password: "p", keepalive: 30,
                                               will: .init(topic: "t/online", payload: "false", retain: true)))
        // fixed header, "MQTT", level 4, flags: user+pass+will retain+will+clean
        XCTAssertEqual(c[0], 0x10)
        XCTAssertEqual(Array(c[2..<10]), [0, 4, 77, 81, 84, 84, 4, UInt8(0xC0 | 0x20 | 0x04 | 0x02)])
        XCTAssertEqual(Array(c[10..<12]), [0, 30])
        var payload: [UInt8] = [0, 2, 97, 98, 0, 8]
        payload += Array("t/online".utf8)
        payload += [0, 5]
        payload += Array("false".utf8)
        payload += [0, 1, 117, 0, 1, 112]
        XCTAssertEqual(Array(c[12...]), payload)
        XCTAssertEqual(Int(c[1]), c.count - 2)
        // no user name: neither user nor password flag
        let anon = [UInt8](try MQTTPacket.connect(clientId: "x", password: "p"))
        XCTAssertEqual(anon[9], 0x02)
        XCTAssertEqual(anon, [0x10, 13, 0, 4, 77, 81, 84, 84, 4, 0x02, 0, 30, 0, 1, 120])

        let p = try MQTTPacket.publish(topic: "a/b", payload: "hi", retain: true)
        XCTAssertEqual([UInt8](p), [0x31, 7, 0, 3, 97, 47, 98, 104, 105])
        XCTAssertEqual([UInt8](try MQTTPacket.publish(topic: "a", payload: "")), [0x30, 3, 0, 1, 97])
        XCTAssertThrowsError(try MQTTPacket.publish(topic: "a/#", payload: "x")) { XCTAssertEqual($0 as? MQTTError, .badTopic) }
        XCTAssertThrowsError(try MQTTPacket.publish(topic: "a/+/b", payload: "x"))
        XCTAssertThrowsError(try MQTTPacket.publish(topic: "", payload: "x"))
        XCTAssertThrowsError(try MQTTPacket.connect(clientId: String(repeating: "x", count: 70000)))
        XCTAssertEqual([UInt8](MQTTPacket.ping), [0xC0, 0])
        XCTAssertEqual([UInt8](MQTTPacket.disconnect), [0xE0, 0])

        var stream = p
        stream.append(contentsOf: [0x20, 0x02, 0, 0, 0x30])
        let parsed = MQTTPacket.parse(stream)
        XCTAssertEqual(parsed.packets.map(\.type), [3, 2])
        XCTAssertEqual(parsed.packets[0].flags, 1)
        XCTAssertEqual([UInt8](parsed.rest), [0x30])
        XCTAssertFalse(parsed.malformed)
        // a long PUBLISH split anywhere comes back whole
        let long = try MQTTPacket.publish(topic: "t", payload: String(repeating: "z", count: 300))
        for cut in [1, 2, 3, 100, long.count - 1] {
            let a = MQTTPacket.parse(long.prefix(cut))
            XCTAssertTrue(a.packets.isEmpty)
            let b = MQTTPacket.parse(a.rest + long.suffix(from: cut))
            XCTAssertEqual(b.packets.first?.body.count, 303)
            XCTAssertTrue(b.rest.isEmpty)
        }
        XCTAssertTrue(MQTTPacket.parse(Data([0x30, 0xFF, 0xFF, 0xFF, 0xFF, 0x01])).malformed)
        XCTAssertEqual(MQTTPacket.connackError(4), "bad user name or password")
        XCTAssertEqual(MQTTPacket.connackError(9), "refused (9)")
    }

    func testConnectPublishReconnectStop() async throws {
        let broker = try await FakeBroker()
        let m = MQTTPublisher(retryInitial: 0.2)
        let log = StateLog()
        m.onChange = { log.append($0.state) }
        defer {
            m.stop()
            broker.close()
        }
        XCTAssertThrowsError(try m.start(MQTTConfig(host: "127.0.0.1", prefix: "a/#")))
        XCTAssertThrowsError(try m.start(MQTTConfig(host: " ")))
        XCTAssertFalse(m.statusUpdate(["connected": true]))   // before the broker: kept for later
        try m.start(MQTTConfig(host: "127.0.0.1", port: broker.port, prefix: "lab/meter/", clientId: "test1", keepalive: 1))
        XCTAssertEqual(m.status.broker, "127.0.0.1:\(broker.port)")
        try await waitUntil(3, "on") { m.status.state == .on }
        XCTAssertEqual(broker.connects[0].clientId, "test1")
        XCTAssertEqual(broker.connects[0].flags & 0x24, 0x24)   // will + will retain
        XCTAssertEqual(broker.connects[0].keepalive, 5)          // clamped
        XCTAssertTrue(m.reading(MeterReading(value: "1.5", unit: "V", mode: "DCV"), at: Date(timeIntervalSince1970: 0)))
        try await waitUntil(3, "3 publishes") { broker.publishes.count >= 3 }
        XCTAssertEqual(broker.publishes[0], .init(topic: "lab/meter/online", payload: "true", retain: true))
        XCTAssertEqual(broker.publishes[1], .init(topic: "lab/meter/status", payload: #"{"connected":true}"#, retain: true))
        XCTAssertEqual(broker.publishes[2].topic, "lab/meter/reading")
        XCTAssertFalse(broker.publishes[2].retain)
        let r = try JSONDecoder().decode(ReadingPayload.self, from: Data(broker.publishes[2].payload.utf8))
        XCTAssertEqual(r.v, 1.5)
        XCTAssertEqual(r.base, "V")
        XCTAssertEqual(m.status.sent, 1)

        // the broker drops the connection: the publisher comes back by itself
        broker.dropFirst()
        try await waitUntil(3, "waiting") { m.status.state == .waiting }
        XCTAssertFalse(m.reading(MeterReading(value: "2", unit: "V", mode: "DCV")))
        try await waitUntil(4, "reconnect") { m.status.state == .on && broker.connects.count == 2 }
        // the status is sent again on reconnect
        try await waitUntil(3, "status again") { broker.publishes.filter { $0.topic == "lab/meter/status" }.count == 2 }
        XCTAssertTrue(m.statusUpdate(DeviceSnapshot(connected: true, screen: "DMM")))
        try await waitUntil(3, "device status") { broker.publishes.last?.payload.contains("batteryPct") == true }
        XCTAssertEqual(broker.publishes.last?.payload,
                       #"{"batteryPct":null,"charging":null,"connected":true,"hw":null,"screen":"DMM","version":null}"#)
        m.stop()
        try await waitUntil(3, "DISCONNECT") { broker.disconnected }
        XCTAssertEqual(broker.publishes.last, .init(topic: "lab/meter/online", payload: "false", retain: true))
        XCTAssertEqual(m.status.state, .off)
        XCTAssertEqual(m.status.broker, "")
        XCTAssertEqual(Array(log.all.prefix(4)), [.connecting, .on, .waiting, .connecting])
        XCTAssertEqual(log.all.last, .off)
    }

    func testRefusedLoginIsReportedAndRetried() async throws {
        let broker = try await FakeBroker(code: 4)
        let m = MQTTPublisher(retryInitial: 0.1)
        defer {
            m.stop()
            broker.close()
        }
        try m.start(MQTTConfig(host: "127.0.0.1", port: broker.port, username: "x", password: "y"))
        try await waitUntil(3, "waiting") { m.status.state == .waiting }
        XCTAssertEqual(m.status.error, "bad user name or password")
        XCTAssertEqual(broker.connects[0].flags & 0xC0, 0xC0)
        XCTAssertTrue(broker.connects[0].clientId.hasPrefix("openscope-"))
        try await waitUntil(3, "retry") { broker.connects.count >= 2 }
    }

    func testNoBrokerIsWaitingWithError() async throws {
        // a port nobody listens on: bind and release one
        let broker = try await FakeBroker()
        let port = broker.port
        broker.close()
        try await Task.sleep(nanoseconds: 50_000_000)
        let m = MQTTPublisher(retryInitial: 5)
        defer { m.stop() }
        try m.start(MQTTConfig(host: "127.0.0.1", port: port))
        try await waitUntil(3, "waiting") { m.status.state == .waiting }
        XCTAssertFalse(m.status.error.isEmpty)
        m.stop()
        XCTAssertEqual(m.status.state, .off)
        // TLS picks the TLS port
        let t = try m.start(MQTTConfig(host: "127.0.0.1", tls: true))
        XCTAssertEqual(t.broker, "127.0.0.1:8883")
        XCTAssertEqual(t.state, .connecting)
        m.stop()
    }
}
