// Local HTTP API for dashboards and home automation (Grafana, Home Assistant,
// Node-RED, scripts). Listens on 127.0.0.1 only and is off until the user
// enables it. Reading endpoints are open to local programs; sending commands
// needs "allow control" and the per-session token.
//
//   GET  /              one line listing the endpoints
//   GET  /api/reading   latest multimeter reading (JSON)
//   GET  /api/state     reading, device, system status, screen (JSON)
//   GET  /api/events    Server-Sent Events: one "reading" event per reading
//   GET  /metrics       Prometheus text format
//   POST /api/command   {"command": "MEAS:MODE DCV"} with "Authorization: Bearer <token>"
import Foundation
import Network

/// The local HTTP API (port of apps/desktop/main/api.js).
///
/// Thread-safe: all state lives on a private serial queue, so the methods can
/// be called from the main actor or anywhere else.
public final class LocalAPIServer: @unchecked Sendable {
    /// Largest accepted request body (POST /api/command).
    public static let maxBody = 4096
    /// Largest accepted request line plus headers.
    public static let maxHeader = 16384
    /// Connections open at once (SSE streams included); more are refused.
    public static let maxConnections = 64
    /// A request must arrive completely within this time.
    public static let requestTimeout: TimeInterval = 10
    /// An SSE client this far behind (unsent bytes) is dropped.
    static let maxSSEBacklog = 256 * 1024

    private let getSnapshot: @Sendable () async -> DeviceSnapshot
    private let runner: CommandRunner
    private let box = QueueBox(label: "OpenScope.LocalAPIServer")

    // queue-only state
    private var listener: NWListener?
    private var allowControl = false
    private var token = ""
    private var connections: [ObjectIdentifier: Connection] = [:]

    /// - Parameters:
    ///   - getSnapshot: the current device state; called off the main thread for
    ///     every request, so it must be cheap and thread-safe (a lock-protected
    ///     copy, for example).
    ///   - runner: runs POST /api/command lines on the meter.
    public convenience init(getSnapshot: @escaping @Sendable () -> DeviceSnapshot, runner: CommandRunner) {
        self.init(snapshot: { getSnapshot() }, runner: runner)
    }

    /// Variant for state owned by an actor: `{ await MainActor.run { model.snapshot } }`.
    public init(snapshot: @escaping @Sendable () async -> DeviceSnapshot, runner: CommandRunner) {
        self.getSnapshot = snapshot
        self.runner = runner
    }

    deinit {
        listener?.cancel()
        for c in connections.values { c.connection.cancel() }
    }

    /// True while the listener is up.
    public var isRunning: Bool { box.sync { listener != nil } }

    /// Starts (or restarts) the server on 127.0.0.1:`port` (0: any free port)
    /// with a new random token. Returns the base URL and the bearer token.
    @discardableResult
    public func start(port: UInt16, allowControl: Bool = false) async throws -> (url: URL, token: String) {
        stop()
        let (params, nwPort) = listenerParameters(host: "127.0.0.1", port: port)
        let listener: NWListener
        do {
            listener = try NWListener(using: params, on: nwPort)
        } catch {
            throw ServerError.listenFailed(errorText(error))
        }
        let token = LocalAPIServer.makeToken()
        box.sync {
            self.listener = listener
            self.allowControl = allowControl
            self.token = token
        }
        listener.newConnectionHandler = { [weak self] conn in self?.accept(conn) }
        do {
            let bound = try await startListener(listener, queue: box.queue) { [weak self, weak listener] _ in
                guard let self, let listener else { return }
                self.box.sync { if self.listener === listener { self.stopLocked() } }
            }
            guard let url = URL(string: "http://127.0.0.1:\(bound)") else {
                throw ServerError.listenFailed("bad port \(bound)")
            }
            return (url, token)
        } catch {
            box.sync { if self.listener === listener { self.listener = nil } }
            throw error
        }
    }

    /// Stops the listener and closes every connection (SSE streams included).
    public func stop() {
        box.sync { stopLocked() }
    }

    private func stopLocked() {
        listener?.cancel()
        listener = nil
        for c in connections.values { c.close() }
        connections.removeAll()
    }

    /// Sends one `reading` event to every SSE client.
    public func broadcast(_ reading: ReadingPayload) {
        let event = Data("event: reading\ndata: \(jsonString(reading))\n\n".utf8)
        box.async { [weak self] in
            guard let self else { return }
            for c in self.connections.values where c.isSSE {
                if c.backlog > LocalAPIServer.maxSSEBacklog {
                    c.close()
                    self.connections[ObjectIdentifier(c)] = nil
                } else {
                    c.write(event)
                }
            }
        }
    }

    /// Sends `reading`, measured at `time`, to every SSE client.
    public func broadcast(_ reading: MeterReading, at time: Date = Date()) {
        broadcast(ReadingPayload(reading, time: time))
    }

    /// Number of open SSE streams (for status displays and tests).
    public var eventClientCount: Int { box.sync { connections.values.filter(\.isSSE).count } }

    // MARK: - Pure helpers

    /// 16 random bytes as hex. `SystemRandomNumberGenerator` is
    /// cryptographically secure on Apple platforms.
    public static func makeToken() -> String {
        var rng = SystemRandomNumberGenerator()
        return (0..<16).map { _ in String(format: "%02x", UInt8.random(in: 0...255, using: &rng)) }.joined()
    }

    /// DNS-rebinding guard: a web page that points its own name at 127.0.0.1
    /// still sends its name in Host, so only loopback names are accepted.
    public static func isLocalHost(_ host: String?) -> Bool {
        guard let host else { return false }
        return host.wholeMatch(of: /(?i)(localhost|127\.0\.0\.1|\[::1\])(:\d+)?/) != nil
    }

    /// Byte-wise comparison whose time does not depend on where they differ.
    static func constantTimeEqual(_ a: String, _ b: String) -> Bool {
        let x = Array(a.utf8), y = Array(b.utf8)
        guard x.count == y.count else { return false }
        var diff: UInt8 = 0
        for i in 0..<x.count { diff |= x[i] ^ y[i] }
        return diff == 0
    }

    /// Prometheus label value: backslash and quote escaped, newlines as spaces.
    static func promLabel(_ s: String) -> String {
        s.replacingOccurrences(of: "\\", with: "\\\\").replacingOccurrences(of: "\"", with: "\\\"")
            .replacingOccurrences(of: "\n", with: " ")
    }

    /// A sample value as JavaScript prints numbers: "80", "3.95", "12.345".
    static func promNumber(_ v: Double) -> String {
        if v.isNaN { return "NaN" }
        if v.isInfinite { return v > 0 ? "+Inf" : "-Inf" }
        if v == v.rounded(), abs(v) < 1e15 { return String(Int64(v)) }
        return "\(v)"
    }

    /// The /metrics page (Prometheus text format 0.0.4).
    public static func metrics(_ s: DeviceSnapshot) -> String {
        var lines = [
            "# HELP openscope_connected 1 when the meter is connected.",
            "# TYPE openscope_connected gauge",
            "openscope_connected \(s.connected ? 1 : 0)",
        ]
        if let r = s.reading, let v = r.baseValue, v.isFinite {
            lines += [
                "# HELP openscope_reading Multimeter reading in base units (V, A, Ohm, F, degC).",
                "# TYPE openscope_reading gauge",
                "openscope_reading{unit=\"\(promLabel(r.baseUnit))\",mode=\"\(promLabel(r.mode))\"} \(promNumber(v))",
            ]
        }
        if let sys = s.system {
            lines += [
                "# TYPE openscope_battery_percent gauge",
                "openscope_battery_percent \(sys.batteryPct)",
                "# TYPE openscope_battery_volts gauge",
                "openscope_battery_volts \(promNumber(Double(sys.batteryMv) / 1000))",
                "# TYPE openscope_cpu_load_percent gauge",
                "openscope_cpu_load_percent \(promNumber(sys.loadPct))",
            ]
        }
        return lines.joined(separator: "\n") + "\n"
    }

    /// The reply to one request (everything except the SSE stream).
    func respond(to req: HTTPRequest, allowControl: Bool, token: String) async -> HTTPResponse {
        if !LocalAPIServer.isLocalHost(req.header("host")) { return .error(403, "forbidden host") }
        switch (req.method, req.path) {
        case ("GET", "/api/reading"):
            return .json(200, ReadingResponse(snapshot: await getSnapshot()))
        case ("GET", "/api/state"):
            return .json(200, StatePayload(snapshot: await getSnapshot()))
        case ("GET", "/metrics"):
            return .text(200, LocalAPIServer.metrics(await getSnapshot()), type: "text/plain; version=0.0.4")
        case ("POST", "/api/command"):
            return await command(req, allowControl: allowControl, token: token)
        case ("GET", "/"):
            return .text(200, "OpenScope API: /api/reading /api/state /api/events /metrics POST /api/command\n")
        default:
            return .error(404, "not found")
        }
    }

    private struct CommandBody: Decodable { var command: String? }

    private func command(_ req: HTTPRequest, allowControl: Bool, token: String) async -> HTTPResponse {
        if !allowControl { return .error(403, "control is disabled in the app") }
        let auth = req.header("authorization") ?? ""
        let given = auth.replacing(/^(?i)Bearer\s+/, with: "")
        if token.isEmpty || !LocalAPIServer.constantTimeEqual(given, token) { return .error(401, "bad token") }
        if (req.header("content-type") ?? "").range(of: "^application/json", options: [.regularExpression, .caseInsensitive]) == nil {
            return .error(415, "JSON expected")
        }
        guard let body = try? JSONDecoder().decode(CommandBody.self, from: req.body) else {
            return .error(400, "bad JSON")
        }
        guard let command = body.command, !command.trimmingCharacters(in: .whitespaces).isEmpty,
              !command.contains(where: { $0 == "\r" || $0 == "\n" || $0 == "\r\n" }),
              command.utf8.count <= Cmd.maxLine else {
            return .error(400, "command must be one protocol line")
        }
        if command.firstMatch(of: /^\s*(?i)BOOTLOADER/) != nil { return .error(403, "not over the API") }
        do {
            return .json(200, ["reply": try await runner.command(command)])
        } catch {
            return .error(502, errorText(error))
        }
    }

    // MARK: - Connections (queue only)

    private func accept(_ nw: NWConnection) {
        guard listener != nil, connections.count < LocalAPIServer.maxConnections else {
            nw.cancel()
            return
        }
        let c = Connection(nw)
        let id = ObjectIdentifier(c)
        connections[id] = c
        nw.stateUpdateHandler = { [weak self, weak c] state in
            switch state {
            case .failed, .cancelled:
                guard let self, let c else { return }
                c.closed = true
                self.connections[id] = nil
            default:
                break
            }
        }
        nw.start(queue: box.queue)
        box.queue.asyncAfter(deadline: .now() + LocalAPIServer.requestTimeout) { [weak self, weak c] in
            guard let self, let c, !c.handled, !c.closed else { return }
            c.write(HTTPResponse.error(408, "request timeout").serialized, thenClose: true)
            self.connections[id] = nil
        }
        receive(c)
    }

    private func receive(_ c: Connection) {
        c.connection.receive(minimumIncompleteLength: 1, maximumLength: 16384) { [weak self, weak c] data, _, done, error in
            guard let self, let c else { return }
            self.box.async { self.received(c, data: data, done: done || error != nil) }
        }
    }

    private func received(_ c: Connection, data: Data?, done: Bool) {
        guard !c.closed, !c.handled else { return }
        if let data { c.buffer.append(data) }
        switch HTTPRequestParser.parse(c.buffer, maxHeader: LocalAPIServer.maxHeader, maxBody: LocalAPIServer.maxBody) {
        case .failure(let status, let message):
            c.handled = true
            c.write(HTTPResponse.error(status, message).serialized, thenClose: true)
        case .incomplete(let expectContinue):
            if done {
                c.close()
                connections[ObjectIdentifier(c)] = nil
                return
            }
            if expectContinue && !c.sentContinue {
                c.sentContinue = true
                c.write(Data("HTTP/1.1 100 Continue\r\n\r\n".utf8))
            }
            receive(c)
        case .complete(let req):
            c.handled = true
            c.buffer = Data()
            handle(req, on: c)
        }
    }

    private func handle(_ req: HTTPRequest, on c: Connection) {
        if req.method == "GET", req.path == "/api/events", LocalAPIServer.isLocalHost(req.header("host")) {
            c.isSSE = true
            var head = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n"
            head += "X-Content-Type-Options: nosniff\r\nConnection: keep-alive\r\n\r\n: openscope\n\n"
            c.write(Data(head.utf8))
            drain(c)   // notice when the client goes away
            return
        }
        let allow = allowControl, token = token
        Task { [weak self] in
            guard let self else { return }
            let response = await self.respond(to: req, allowControl: allow, token: token)
            self.box.async { c.write(response.serialized, thenClose: true) }
        }
    }

    /// Reads and discards whatever an SSE client sends until it closes.
    private func drain(_ c: Connection) {
        c.connection.receive(minimumIncompleteLength: 1, maximumLength: 4096) { [weak self, weak c] _, _, done, error in
            guard let self, let c else { return }
            self.box.async {
                if done || error != nil {
                    c.close()
                    self.connections[ObjectIdentifier(c)] = nil
                } else if !c.closed {
                    self.drain(c)
                }
            }
        }
    }

    /// One client connection; touched on the server queue only.
    private final class Connection: @unchecked Sendable {
        let connection: NWConnection
        var buffer = Data()
        var handled = false
        var sentContinue = false
        var isSSE = false
        var closed = false
        /// Bytes handed to the connection and not yet sent.
        var backlog = 0

        init(_ connection: NWConnection) { self.connection = connection }

        func write(_ data: Data, thenClose: Bool = false) {
            guard !closed else { return }
            backlog += data.count
            let size = data.count
            connection.send(content: data, contentContext: thenClose ? .finalMessage : .defaultMessage,
                            isComplete: true, completion: .contentProcessed { [weak self] _ in
                guard let self else { return }
                // completion runs on the connection's queue, which is the server queue
                self.backlog -= size
                if thenClose { self.connection.cancel() }
            })
            if thenClose { closed = true }
        }

        func close() {
            closed = true
            connection.cancel()
        }
    }
}
