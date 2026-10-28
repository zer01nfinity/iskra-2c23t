// Minimal MQTT 3.1.1 publisher (no dependencies): CONNECT with a last will,
// PUBLISH at QoS 0, PINGREQ keep-alive, DISCONNECT, and reconnect with
// back-off. Topics:
//   <prefix>/online   "true" / "false" (retained; "false" is the last will)
//   <prefix>/reading  every multimeter reading as JSON
//   <prefix>/status   connection, device and battery as JSON (retained)
import Foundation
import Network

public enum MQTTError: Error, Equatable, LocalizedError {
    case stringTooLong
    case packetTooLarge
    case badTopic
    case badConfig(String)

    public var errorDescription: String? {
        switch self {
        case .stringTooLong: return "string too long"
        case .packetTooLarge: return "packet too large"
        case .badTopic: return "bad topic"
        case .badConfig(let s): return s
        }
    }
}

/// One MQTT control packet split off a byte stream.
public struct MQTTFrame: Equatable, Sendable {
    /// Packet type (1 CONNECT, 2 CONNACK, 3 PUBLISH, 12 PINGREQ, 13 PINGRESP, 14 DISCONNECT).
    public var type: UInt8
    public var flags: UInt8
    public var body: Data
}

/// Pure MQTT 3.1.1 packet encoders and the stream splitter.
public enum MQTTPacket {
    /// Largest remaining length the 4-byte encoding can carry.
    public static let maxRemainingLength = 268_435_455

    /// The variable-length "remaining length" field.
    public static func remainingLength(_ n: Int) throws -> [UInt8] {
        guard n >= 0, n <= maxRemainingLength else { throw MQTTError.packetTooLarge }
        var n = n
        var out: [UInt8] = []
        repeat {
            var b = UInt8(n % 128)
            n /= 128
            if n > 0 { b |= 0x80 }
            out.append(b)
        } while n > 0
        return out
    }

    /// A UTF-8 string with its 16-bit big-endian length.
    static func string(_ s: String) throws -> Data {
        let b = Data(s.utf8)
        guard b.count <= 0xFFFF else { throw MQTTError.stringTooLong }
        var out = Data([UInt8(b.count >> 8), UInt8(b.count & 0xFF)])
        out.append(b)
        return out
    }

    static func packet(_ type: UInt8, _ flags: UInt8, _ body: Data) throws -> Data {
        var out = Data([(type << 4) | (flags & 0x0F)])
        out.append(contentsOf: try remainingLength(body.count))
        out.append(body)
        return out
    }

    /// The last will: published by the broker when the connection drops.
    public struct Will: Equatable, Sendable {
        public var topic: String
        public var payload: String
        public var retain: Bool

        public init(topic: String, payload: String, retain: Bool = false) {
            self.topic = topic
            self.payload = payload
            self.retain = retain
        }
    }

    /// CONNECT. The password is sent only together with a user name.
    public static func connect(clientId: String, username: String = "", password: String = "",
                               keepalive: UInt16 = 30, will: Will? = nil, clean: Bool = true) throws -> Data {
        var flags: UInt8 = clean ? 0x02 : 0
        var payload = try string(clientId)
        if let will {
            flags |= 0x04 | (will.retain ? 0x20 : 0)
            payload.append(try string(will.topic))
            payload.append(try string(will.payload))
        }
        if !username.isEmpty {
            flags |= 0x80
            payload.append(try string(username))
            if !password.isEmpty {
                flags |= 0x40
                payload.append(try string(password))
            }
        }
        var body = try string("MQTT")
        body.append(contentsOf: [4, flags, UInt8(keepalive >> 8), UInt8(keepalive & 0xFF)])
        body.append(payload)
        return try packet(1, 0, body)
    }

    /// PUBLISH at QoS 0. Topics with wildcards (# +) are refused.
    public static func publish(topic: String, payload: String, retain: Bool = false) throws -> Data {
        guard !topic.isEmpty, !topic.contains("#"), !topic.contains("+") else { throw MQTTError.badTopic }
        var body = try string(topic)
        body.append(Data(payload.utf8))
        return try packet(3, retain ? 1 : 0, body)
    }

    public static let ping = Data([0xC0, 0x00])
    public static let disconnect = Data([0xE0, 0x00])

    /// Splits `buffer` into complete packets; `rest` holds the bytes of an
    /// incomplete one. A malformed length (5 continuation bytes) sets `malformed`.
    public static func parse(_ buffer: Data) -> (packets: [MQTTFrame], rest: Data, malformed: Bool) {
        let buf = [UInt8](buffer)
        var out: [MQTTFrame] = []
        var pos = 0
        var malformed = false
        while buf.count - pos >= 2 {
            var mult = 1
            var len = 0
            var k = pos + 1
            var ok = false
            var i = 0
            while i < 4 && k < buf.count {
                len += Int(buf[k] & 0x7F) * mult
                mult *= 128
                let more = buf[k] & 0x80 != 0
                k += 1
                i += 1
                if !more {
                    ok = true
                    break
                }
            }
            if !ok {
                if i == 4 { malformed = true }
                break
            }
            if buf.count < k + len { break }
            out.append(MQTTFrame(type: buf[pos] >> 4, flags: buf[pos] & 0x0F, body: Data(buf[k..<(k + len)])))
            pos = k + len
        }
        return (out, Data(buf[pos...]), malformed)
    }

    static let connackErrors = ["", "unacceptable protocol version", "client id rejected", "server unavailable",
                                "bad user name or password", "not authorised"]

    /// Text for a CONNACK return code.
    public static func connackError(_ code: UInt8) -> String {
        Int(code) < connackErrors.count ? connackErrors[Int(code)] : "refused (\(code))"
    }
}

/// Broker settings for `MQTTPublisher.start`.
public struct MQTTConfig: Equatable, Sendable {
    public var host: String
    /// nil or 0: 1883, or 8883 with TLS.
    public var port: UInt16?
    public var tls: Bool
    /// Topic prefix; trailing slashes are removed. Empty means "openscope".
    public var prefix: String
    public var username: String
    public var password: String
    /// nil: a random "openscope-xxxxxxxx".
    public var clientId: String?
    /// Seconds, clamped to 5...600.
    public var keepalive: Int
    /// Retain the reading messages.
    public var retain: Bool

    public init(host: String, port: UInt16? = nil, tls: Bool = false, prefix: String = "openscope",
                username: String = "", password: String = "", clientId: String? = nil,
                keepalive: Int = 30, retain: Bool = false) {
        self.host = host
        self.port = port
        self.tls = tls
        self.prefix = prefix
        self.username = username
        self.password = password
        self.clientId = clientId
        self.keepalive = keepalive
        self.retain = retain
    }
}

/// What the publisher is doing, for the settings view.
public struct MQTTStatus: Equatable, Sendable {
    public enum State: String, Sendable { case off, connecting, on, waiting }

    public var state: State
    /// Last error ("bad user name or password", "connection refused", ...).
    public var error: String
    /// PUBLISH packets sent through `publish`.
    public var sent: Int
    /// "host:port", empty when off.
    public var broker: String
}

/// `<prefix>/status` payload: connection, device and battery (nulls kept).
public struct MQTTDeviceStatus: Encodable, Equatable, Sendable {
    public var connected: Bool
    public var version: String?
    public var hw: String?
    public var screen: String
    public var batteryPct: Int?
    public var charging: Bool?

    public init(_ s: DeviceSnapshot) {
        connected = s.connected
        version = s.idn?.version
        hw = s.idn?.hw
        screen = s.screen
        batteryPct = s.system?.batteryPct
        charging = s.system?.charging
    }

    enum CodingKeys: String, CodingKey { case connected, version, hw, screen, batteryPct, charging }

    public func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(connected, forKey: .connected)
        try c.encode(version, forKey: .version)
        try c.encode(hw, forKey: .hw)
        try c.encode(screen, forKey: .screen)
        try c.encode(batteryPct, forKey: .batteryPct)
        try c.encode(charging, forKey: .charging)
    }
}

/// The MQTT publisher (port of apps/desktop/main/mqtt.js).
///
/// Thread-safe: everything runs on a private serial queue. `onChange` is
/// called on that queue; hop to the main actor there
/// (`publisher.onChange = { s in Task { @MainActor in model.mqtt = s } }`).
public final class MQTTPublisher: @unchecked Sendable {
    private struct Settings {
        var host: String
        var port: UInt16
        var tls: Bool
        var prefix: String
        var username: String
        var password: String
        var clientId: String
        var keepalive: Int
        var retain: Bool
        func topic(_ name: String) -> String { "\(prefix)/\(name)" }
    }

    /// Received bytes kept while waiting for the rest of a packet.
    static let maxReceiveBuffer = 65536

    private let box = QueueBox(label: "OpenScope.MQTTPublisher")
    private let retryInitial: TimeInterval
    private let retryMax: TimeInterval

    // queue-only state
    private var settings: Settings?
    private var connection: NWConnection?
    private var state: MQTTStatus.State = .off
    private var error = ""
    private var sent = 0
    private var retry: TimeInterval
    private var retryWork: DispatchWorkItem?
    private var pingTimer: DispatchSourceTimer?
    private var rx = Data()
    private var lastRx = Date()
    private var lastPing = Date()
    private var lastStatus: String?
    private var changeHandler: (@Sendable (MQTTStatus) -> Void)?

    /// - Parameters:
    ///   - retryInitial: first reconnect delay; doubles up to `retryMax`.
    public init(retryInitial: TimeInterval = 1, retryMax: TimeInterval = 60) {
        self.retryInitial = retryInitial
        self.retryMax = retryMax
        self.retry = retryInitial
    }

    deinit {
        retryWork?.cancel()
        pingTimer?.cancel()
        connection?.cancel()
    }

    /// Called on the publisher's queue on every state change.
    public var onChange: (@Sendable (MQTTStatus) -> Void)? {
        get { box.sync { changeHandler } }
        set { box.sync { changeHandler = newValue } }
    }

    /// The current state.
    public var status: MQTTStatus { box.sync { statusLocked() } }

    private func statusLocked() -> MQTTStatus {
        MQTTStatus(state: state, error: error, sent: sent, broker: settings.map { "\($0.host):\($0.port)" } ?? "")
    }

    private func setState(_ s: MQTTStatus.State, error e: String? = nil) {
        state = s
        if let e { error = e }
        changeHandler?(statusLocked())
    }

    /// Connects to the broker (stopping any earlier connection) and keeps
    /// reconnecting until `stop()`. Throws for a missing host or a prefix
    /// with wildcards.
    @discardableResult
    public func start(_ config: MQTTConfig) throws -> MQTTStatus {
        try box.sync {
            stopLocked()
            var prefix = config.prefix.isEmpty ? "openscope" : config.prefix
            while prefix.hasSuffix("/") { prefix.removeLast() }
            let host = config.host.trimmingCharacters(in: .whitespaces)
            guard !host.isEmpty, !prefix.isEmpty, !prefix.contains("#"), !prefix.contains("+") else {
                throw MQTTError.badConfig("host and a topic prefix without # or + are required")
            }
            let port = (config.port ?? 0) != 0 ? (config.port ?? 0) : (config.tls ? 8883 : 1883)
            settings = Settings(host: host, port: port, tls: config.tls, prefix: prefix, username: config.username,
                                password: config.password,
                                clientId: config.clientId.flatMap { $0.isEmpty ? nil : $0 } ?? MQTTPublisher.randomClientId(),
                                keepalive: max(5, min(600, config.keepalive)), retain: config.retain)
            retry = retryInitial
            open()
            return statusLocked()
        }
    }

    static func randomClientId() -> String {
        "openscope-" + String(format: "%08x", UInt32.random(in: 0...UInt32.max))
    }

    /// Says "offline", disconnects cleanly and stops reconnecting.
    public func stop() {
        box.sync { stopLocked() }
    }

    private func stopLocked() {
        retryWork?.cancel()
        retryWork = nil
        pingTimer?.cancel()
        pingTimer = nil
        let conn = connection
        if let conn, state == .on, let s = settings,
           let off = try? MQTTPacket.publish(topic: s.topic("online"), payload: "false", retain: true) {
            // a clean DISCONNECT suppresses the will, so say "offline" first
            conn.send(content: off, completion: .contentProcessed { _ in })
        }
        settings = nil
        connection = nil
        if let conn {
            conn.send(content: MQTTPacket.disconnect, contentContext: .finalMessage, isComplete: true,
                      completion: .contentProcessed { _ in conn.cancel() })
            box.queue.asyncAfter(deadline: .now() + 1) { conn.cancel() }
        }
        if state != .off { setState(.off, error: "") }
    }

    /// Publishes `payload` to `<prefix>/<name>`; false when not connected.
    @discardableResult
    public func publish(_ name: String, payload: String, retain: Bool? = nil) -> Bool {
        box.sync { publishLocked(name, payload: payload, retain: retain) }
    }

    private func publishLocked(_ name: String, payload: String, retain: Bool?) -> Bool {
        guard state == .on, let conn = connection, let s = settings,
              let packet = try? MQTTPacket.publish(topic: s.topic(name), payload: payload, retain: retain ?? s.retain)
        else { return false }
        conn.send(content: packet, completion: .contentProcessed { _ in })
        sent += 1
        return true
    }

    /// Publishes a reading to `<prefix>/reading` (retained when configured).
    @discardableResult
    public func reading(_ payload: ReadingPayload) -> Bool {
        publish("reading", payload: jsonString(payload))
    }

    /// Publishes `reading`, measured at `time`.
    @discardableResult
    public func reading(_ reading: MeterReading, at time: Date = Date()) -> Bool {
        self.reading(ReadingPayload(reading, time: time))
    }

    /// Publishes the retained `<prefix>/status`. The last one is kept and sent
    /// again on every (re)connect, also when it was set while offline.
    @discardableResult
    public func statusUpdate<T: Encodable>(_ value: T) -> Bool {
        let text = jsonString(value)
        return box.sync {
            lastStatus = text
            return publishLocked("status", payload: text, retain: true)
        }
    }

    /// Publishes the status of `snapshot` (see `MQTTDeviceStatus`).
    @discardableResult
    public func statusUpdate(_ snapshot: DeviceSnapshot) -> Bool {
        statusUpdate(MQTTDeviceStatus(snapshot))
    }

    // MARK: - Connection (queue only)

    private func open() {
        guard let s = settings, let port = NWEndpoint.Port(rawValue: s.port) else { return }
        setState(.connecting, error: "")
        let tcp = NWProtocolTCP.Options()
        tcp.noDelay = true
        let params = NWParameters(tls: s.tls ? NWProtocolTLS.Options() : nil, tcp: tcp)
        let conn = NWConnection(host: NWEndpoint.Host(s.host), port: port, using: params)
        connection = conn
        rx = Data()
        lastRx = Date()
        conn.stateUpdateHandler = { [weak self, weak conn] st in
            guard let self, let conn else { return }
            switch st {
            case .ready:
                self.sendConnect(conn)
            case .waiting(let e), .failed(let e):
                // NWConnection waits by itself on "connection refused"; we
                // prefer our own back-off and a visible error.
                self.fail(conn, nwErrorText(e))
            case .cancelled:
                self.closed(conn)
            default:
                break
            }
        }
        conn.start(queue: box.queue)
        receive(conn)
        startPingTimer(conn, keepalive: s.keepalive)
    }

    private func sendConnect(_ conn: NWConnection) {
        guard conn === connection, let s = settings else { return }
        do {
            let packet = try MQTTPacket.connect(clientId: s.clientId, username: s.username, password: s.password,
                                                keepalive: UInt16(s.keepalive),
                                                will: .init(topic: s.topic("online"), payload: "false", retain: true))
            conn.send(content: packet, completion: .contentProcessed { _ in })
        } catch {
            fail(conn, errorText(error))
        }
    }

    private func receive(_ conn: NWConnection) {
        conn.receive(minimumIncompleteLength: 1, maximumLength: 65536) { [weak self, weak conn] data, _, done, err in
            guard let self, let conn, conn === self.connection else { return }
            if let data, !data.isEmpty { self.received(conn, data) }
            guard conn === self.connection else { return }
            if let err {
                self.fail(conn, nwErrorText(err))
            } else if done {
                self.fail(conn, self.error.isEmpty ? "connection closed" : self.error)
            } else {
                self.receive(conn)
            }
        }
    }

    private func received(_ conn: NWConnection, _ data: Data) {
        lastRx = Date()
        rx.append(data)
        let (packets, rest, malformed) = MQTTPacket.parse(rx)
        rx = rest
        if malformed || rx.count > MQTTPublisher.maxReceiveBuffer {
            fail(conn, "bad packet from the broker")
            return
        }
        for p in packets where p.type == 2 {   // CONNACK
            guard p.body.count >= 2 else {
                fail(conn, "bad CONNACK")
                return
            }
            let code = p.body[p.body.startIndex + 1]
            if code != 0 {
                fail(conn, MQTTPacket.connackError(code))
                return
            }
            retry = retryInitial
            setState(.on, error: "")
            guard let s = settings else { return }
            if let online = try? MQTTPacket.publish(topic: s.topic("online"), payload: "true", retain: true) {
                conn.send(content: online, completion: .contentProcessed { _ in })
            }
            if let last = lastStatus, let pkt = try? MQTTPacket.publish(topic: s.topic("status"), payload: last, retain: true) {
                conn.send(content: pkt, completion: .contentProcessed { _ in })
            }
            lastPing = Date()
        }
    }

    /// Ticks every keepalive/2: PINGREQ once per keepalive while connected,
    /// and gives up when the broker has been silent for 1.5 keepalives (no
    /// CONNACK or PINGRESP).
    private func startPingTimer(_ conn: NWConnection, keepalive: Int) {
        pingTimer?.cancel()
        let timer = DispatchSource.makeTimerSource(queue: box.queue)
        let tick = Double(keepalive) / 2
        timer.schedule(deadline: .now() + tick, repeating: tick)
        timer.setEventHandler { [weak self, weak conn] in
            guard let self, let conn, conn === self.connection else { return }
            let now = Date()
            if now.timeIntervalSince(self.lastRx) > Double(keepalive) * 1.5 {
                self.fail(conn, "broker timeout")
                return
            }
            if self.state == .on, now.timeIntervalSince(self.lastPing) >= Double(keepalive) - 0.05 {
                self.lastPing = now
                conn.send(content: MQTTPacket.ping, completion: .contentProcessed { _ in })
            }
        }
        pingTimer = timer
        timer.resume()
    }

    private func fail(_ conn: NWConnection, _ message: String) {
        guard conn === connection else { return }
        error = message
        conn.cancel()
        closed(conn)
    }

    private func closed(_ conn: NWConnection) {
        guard conn === connection else { return }
        connection = nil
        pingTimer?.cancel()
        pingTimer = nil
        guard settings != nil else {
            setState(.off, error: "")
            return
        }
        setState(.waiting, error: error.isEmpty ? "connection closed" : error)
        retryWork?.cancel()
        let work = DispatchWorkItem { [weak self] in
            guard let self else { return }
            self.retryWork = nil
            if self.settings != nil, self.connection == nil { self.open() }
        }
        retryWork = work
        box.queue.asyncAfter(deadline: .now() + retry, execute: work)
        retry = min(retryMax, retry * 2)
    }
}
