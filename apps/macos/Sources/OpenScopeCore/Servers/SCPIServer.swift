// SCPI-style raw socket server (port 5025, like bench instruments), so
// PyVISA, LabVIEW, MATLAB or a plain `nc` can drive the meter:
//
//   import pyvisa
//   m = pyvisa.ResourceManager('@py').open_resource('TCPIP::127.0.0.1::5025::SOCKET',
//                                                   read_termination='\n', write_termination='\n')
//   print(m.query('*IDN?'), m.query('MEAS?'))
//   m.write('MEAS:MODE DCV')
//   wave = m.query_binary_values('WAVE?', datatype='B', container=bytes)
//
// Each line is one device command (several may be joined with ";").
// Following SCPI, only queries (a "?" in the command) are answered; the
// meter's "OK" to other commands is swallowed and its errors go to the error
// queue (SYST:ERR?). Block replies (WAVE?, BODE?, SCREENSHOT?) come back as
// IEEE 488.2 definite-length blocks "#<n><len><data>\n", like the USB port.
// Local commands: *CLS, *OPC?, SYST:ERR?. One command runs at a time for all
// clients; listens on 127.0.0.1 unless the user allows the network.
import Foundation
import Network

/// The SCPI socket server (port of apps/desktop/main/scpi.js).
///
/// Thread-safe: listener and client bookkeeping live on a private serial
/// queue; each client's commands run in order in its own task, and a shared
/// `SerialGate` keeps one command in flight on the meter.
public final class SCPIServer: @unchecked Sendable {
    public static let defaultPort: UInt16 = 5025
    /// Longest device command (the firmware's line limit).
    public static let maxLine = Cmd.maxLine
    /// Entries kept in each client's error queue (oldest dropped).
    public static let maxErrors = 20
    /// Bytes buffered without a line end before the buffer is dropped.
    public static let maxBuffer = 4096
    /// Commands queued per client before new ones are refused.
    public static let maxPending = 256

    private let runner: CommandRunner
    private let maxClients: Int
    private let gate: SerialGate
    private let box = QueueBox(label: "OpenScope.SCPIServer")

    // queue-only state
    private var listener: NWListener?
    private var clients: [ObjectIdentifier: Client] = [:]

    /// - Parameters:
    ///   - runner: runs the device commands.
    ///   - maxClients: connections served at once; more get "ERR too many clients".
    ///   - gate: share one with other servers to keep a single command in flight overall.
    public init(runner: CommandRunner, maxClients: Int = 8, gate: SerialGate = SerialGate()) {
        self.runner = runner
        self.maxClients = max(1, maxClients)
        self.gate = gate
    }

    deinit {
        listener?.cancel()
        for c in clients.values { c.close() }
    }

    /// True while the listener is up.
    public var isRunning: Bool { box.sync { listener != nil } }

    /// Clients connected now.
    public var clientCount: Int { box.sync { clients.count } }

    /// Starts (or restarts) on `port` (0: any free port): 127.0.0.1 only, or
    /// every interface when `network` is set. Returns the bound host and port.
    @discardableResult
    public func start(port: UInt16 = SCPIServer.defaultPort, network: Bool = false) async throws -> (host: String, port: UInt16) {
        stop()
        let host = network ? "0.0.0.0" : "127.0.0.1"
        let (params, nwPort) = listenerParameters(host: network ? nil : host, port: port)
        let listener: NWListener
        do {
            listener = try NWListener(using: params, on: nwPort)
        } catch {
            throw ServerError.listenFailed(errorText(error))
        }
        box.sync { self.listener = listener }
        listener.newConnectionHandler = { [weak self] conn in self?.accept(conn) }
        do {
            let bound = try await startListener(listener, queue: box.queue) { [weak self, weak listener] _ in
                guard let self, let listener else { return }
                self.box.sync { if self.listener === listener { self.stopLocked() } }
            }
            return (host, bound)
        } catch {
            box.sync { if self.listener === listener { self.listener = nil } }
            throw error
        }
    }

    /// Stops listening and disconnects every client.
    public func stop() {
        box.sync { stopLocked() }
    }

    private func stopLocked() {
        listener?.cancel()
        listener = nil
        for c in clients.values { c.close() }
        clients.removeAll()
    }

    // MARK: - Pure helpers

    /// IEEE 488.2 definite-length block: "#<digits of len><len><data>\n".
    public static func ieeeBlock(_ bytes: Data) -> Data {
        let len = String(bytes.count)
        var out = Data("#\(len.count)\(len)".utf8)
        out.append(bytes)
        out.append(0x0A)
        return out
    }

    /// Queries whose reply is a block of bytes.
    public static func isBlockQuery(_ command: String) -> Bool {
        command.wholeMatch(of: /(?i)(WAVE|BODE|SCREENSHOT|SCREENSHOT:RLE)\?/) != nil
    }

    /// An error queue entry: `<code>,"<text>"` with double quotes made single.
    static func errorEntry(_ code: Int, _ text: String) -> String {
        "\(code),\"\(text.replacingOccurrences(of: "\"", with: "'"))\""
    }

    /// Splits complete lines (ended by CR or LF) off the front of `buffer`.
    static func takeLines(_ buffer: inout Data) -> [String] {
        var lines: [String] = []
        while let nl = buffer.firstIndex(where: { $0 == 0x0A || $0 == 0x0D }) {
            let line = buffer[buffer.startIndex..<nl]
            lines.append(String(data: line, encoding: .isoLatin1) ?? "")
            buffer = Data(buffer[buffer.index(after: nl)...])
        }
        return lines
    }

    // MARK: - Clients

    enum Item: Sendable {
        case command(String)
        case error(Int, String)
    }

    private func accept(_ nw: NWConnection) {
        guard listener != nil else {
            nw.cancel()
            return
        }
        nw.start(queue: box.queue)
        if clients.count >= maxClients {
            nw.send(content: Data("ERR too many clients\n".utf8), contentContext: .finalMessage, isComplete: true,
                    completion: .contentProcessed { _ in nw.cancel() })
            return
        }
        let client = Client(nw)
        let id = ObjectIdentifier(client)
        clients[id] = client
        nw.stateUpdateHandler = { [weak self] state in
            switch state {
            case .failed, .cancelled:
                guard let self else { return }
                self.clients[id]?.finishInput()
                self.clients[id] = nil
            default:
                break
            }
        }
        let runner = runner, gate = gate
        client.task = Task { [stream = client.stream] in
            var errors: [String] = []
            for await item in stream {
                switch item {
                case .error(let code, let text):
                    SCPIServer.push(&errors, code, text)
                case .command(let text):
                    await SCPIServer.run(text, errors: &errors, runner: runner, gate: gate) { client.write($0) }
                }
            }
            client.finishOutput()
        }
        receive(client)
    }

    private func receive(_ client: Client) {
        client.connection.receive(minimumIncompleteLength: 1, maximumLength: 65536) { [weak self, weak client] data, _, done, error in
            guard let self, let client else { return }
            // the connection runs on the server queue
            if let data, !data.isEmpty { self.received(client, data) }
            if done || error != nil {
                client.finishInput()
            } else {
                self.receive(client)
            }
        }
    }

    private func received(_ client: Client, _ data: Data) {
        client.buffer.append(data)
        for line in SCPIServer.takeLines(&client.buffer) {
            for part in line.split(separator: ";", omittingEmptySubsequences: false) {
                client.enqueue(.command(String(part)))
            }
        }
        if client.buffer.count > SCPIServer.maxBuffer {
            client.buffer = Data()
            client.enqueue(.error(-112, "line too long"))
        }
    }

    /// Runs of CR and LF become one space (scalar-wise: "\r\n" is one Character).
    static func oneLine(_ s: String) -> String {
        var out = String.UnicodeScalarView()
        var inBreak = false
        for u in s.unicodeScalars {
            if u == "\r" || u == "\n" {
                if !inBreak { out.append(" ") }
                inBreak = true
            } else {
                out.append(u)
                inBreak = false
            }
        }
        return String(out)
    }

    static func push(_ errors: inout [String], _ code: Int, _ text: String) {
        errors.append(errorEntry(code, text))
        if errors.count > maxErrors { errors.removeFirst(errors.count - maxErrors) }
    }

    /// One command of one client.
    static func run(_ command: String, errors: inout [String], runner: CommandRunner, gate: SerialGate,
                    write: @Sendable (Data) -> Void) async {
        let c = command.trimmingCharacters(in: .whitespaces)
        if c.isEmpty { return }
        let upper = c.uppercased()
        let query = c.contains("?")
        func line(_ s: String) { write(Data((s + "\n").utf8)) }
        switch upper {
        case "*CLS":
            errors.removeAll()
            return
        case "*OPC?":
            await gate.run {}   // everything queued before has finished
            line("1")
            return
        case "SYST:ERR?", "SYSTEM:ERROR?", "SYST:ERR:NEXT?":
            line(errors.isEmpty ? "0,\"No error\"" : errors.removeFirst())
            return
        default:
            break
        }
        if upper.hasPrefix("BOOTLOADER") {
            push(&errors, -221, "BOOTLOADER is not allowed over the network")
            if query { line("ERR not allowed") }
            return
        }
        if c.unicodeScalars.count > maxLine || c.unicodeScalars.contains(where: { $0.value < 0x20 }) {
            push(&errors, -112, "command too long or not printable")
            if query { line("ERR bad command") }
            return
        }
        let binary = isBlockQuery(c)
        do {
            if binary {
                let data = try await gate.run { try await runner.block(c) }
                if query { write(ieeeBlock(data)) }
            } else {
                let reply = try await gate.run { try await runner.command(c) }
                if isErrorReply(reply) {
                    throw MeterError.device(String(reply.dropFirst(3)).trimmingCharacters(in: .whitespaces))
                }
                if query {
                    line(oneLine(reply))
                }
            }
        } catch {
            let text = errorText(error)
            push(&errors, -200, text)
            if query { line("ERR \(text)") }
        }
    }

    /// One connection. `buffer` is touched on the server queue only; the
    /// stream and the connection are thread-safe.
    private final class Client: @unchecked Sendable {
        let connection: NWConnection
        let stream: AsyncStream<Item>
        private let input: AsyncStream<Item>.Continuation
        var buffer = Data()
        var task: Task<Void, Never>?
        private var overflowed = false

        init(_ connection: NWConnection) {
            self.connection = connection
            (stream, input) = AsyncStream.makeStream(of: Item.self, bufferingPolicy: .bufferingOldest(SCPIServer.maxPending))
        }

        /// Server queue only.
        func enqueue(_ item: Item) {
            if overflowed {
                // report the dropped commands once the queue has room again
                guard case .enqueued = input.yield(.error(-350, "too many queued commands")) else { return }
                overflowed = false
            }
            if case .dropped = input.yield(item) { overflowed = true }
        }

        func write(_ data: Data) {
            connection.send(content: data, completion: .contentProcessed { _ in })
        }

        /// No more input: the queued commands still run, then the connection closes.
        func finishInput() { input.finish() }

        func finishOutput() {
            connection.send(content: nil, contentContext: .finalMessage, isComplete: true,
                            completion: .contentProcessed { [connection] _ in connection.cancel() })
        }

        func close() {
            input.finish()
            task?.cancel()
            connection.cancel()
        }
    }
}
