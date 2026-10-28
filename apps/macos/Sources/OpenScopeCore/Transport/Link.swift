// Request/response link over a byte transport (the meter's USB serial port or
// the demo meter). One command at a time; replies are matched by order, so
// after a timeout the link resynchronises with *IDN? before the next command
// (a late reply would otherwise be taken as the answer to the following one).
import Foundation

/// A full-duplex byte pipe. `start` delivers incoming bytes and the close on a
/// background queue; `write` may be called from any thread.
public protocol ByteTransport: AnyObject, Sendable {
    func start(onData: @escaping @Sendable (Data) -> Void, onClose: @escaping @Sendable () -> Void) throws
    func write(_ data: Data) throws
    func close()
}

public enum LinkError: Error, Equatable, LocalizedError {
    case closed
    case timeout(String)
    case noResponse

    public var errorDescription: String? {
        switch self {
        case .closed: return "link closed"
        case .timeout(let what): return "timeout: \(what)"
        case .noResponse: return "no response from the device"
        }
    }
}

public struct LinkOptions: Sendable {
    public var lineTimeout: Duration = .milliseconds(2500)
    public var blockIdle: Duration = .milliseconds(4000)
    public var quiet: Duration = .milliseconds(150)

    public init(lineTimeout: Duration = .milliseconds(2500), blockIdle: Duration = .milliseconds(4000),
                quiet: Duration = .milliseconds(150)) {
        self.lineTimeout = lineTimeout
        self.blockIdle = blockIdle
        self.quiet = quiet
    }
}

public actor Link {
    private enum Reply {
        case line(String)
        case block(Data)
    }

    private struct Waiter {
        let id: UInt64
        let binary: Bool
        let what: String
        var progress: ContinuousClock.Instant
        let continuation: CheckedContinuation<Reply, Error>
    }

    private let transport: ByteTransport
    private let options: LinkOptions
    private var decoder = FrameDecoder()
    private var waiter: Waiter?
    private var nextId: UInt64 = 0
    private var busy = false
    private var queue: [CheckedContinuation<Void, Never>] = []
    private var needsResync = true   // whatever an earlier session left in the pipe
    private var lastRx = ContinuousClock.now
    public private(set) var isClosed = false
    private var onStream: (@Sendable (String) -> Void)?
    private var onClose: (@Sendable () -> Void)?

    public init(transport: ByteTransport, options: LinkOptions = LinkOptions()) {
        self.transport = transport
        self.options = options
    }

    /// Starts reading. `stream` gets MEAS:STREAM lines (without the "="),
    /// `closed` is called once when the transport goes away.
    public func open(stream: (@Sendable (String) -> Void)? = nil, closed: (@Sendable () -> Void)? = nil) throws {
        onStream = stream
        onClose = closed
        try transport.start(
            onData: { [weak self] data in Task { await self?.received(data) } },
            onClose: { [weak self] in Task { await self?.shutdown() } }
        )
    }

    public func setStreamHandler(_ handler: (@Sendable (String) -> Void)?) {
        onStream = handler
    }

    private func received(_ data: Data) {
        if ProcessInfo.processInfo.environment["OPENSCOPE_DEBUG"] != nil {
            FileHandle.standardError.write(Data("RX \(data.count): \(String(decoding: data.prefix(120), as: UTF8.self).debugDescription)\n".utf8))
        }
        lastRx = .now
        decoder.push(data)
        pump()
    }

    private func pump() {
        // Stream lines arrive only between replies, so they are always at the
        // front of the buffer, also while a block is awaited.
        while decoder.first == 0x3D {
            guard let line = decoder.takeLine() else { return }
            onStream?(String(line.dropFirst()))
        }
        guard let w = waiter else { return }
        if w.binary {
            guard let res = decoder.takeBlock() else {
                if decoder.count > 0 { waiter?.progress = .now }
                return
            }
            switch res {
            case .success(let data): finish(.success(.block(data)))
            case .failure(let e): finish(.failure(e))
            }
        } else if let line = decoder.takeLine() {
            finish(.success(.line(line)))
        }
    }

    private func finish(_ result: Result<Reply, Error>) {
        guard let w = waiter else { return }
        waiter = nil
        w.continuation.resume(with: result)
    }

    private func watchdog(id: UInt64) async {
        while true {
            guard let w = waiter, w.id == id else { return }
            let limit = w.binary ? options.blockIdle : options.lineTimeout
            let idle = ContinuousClock.now - w.progress
            if idle >= limit {
                needsResync = true
                finish(.failure(LinkError.timeout(w.what)))
                return
            }
            try? await Task.sleep(for: limit - idle)
        }
    }

    /// Sends `text` (unless nil) and waits for the next line or block.
    private func exchange(_ text: String?, binary: Bool) async throws -> Reply {
        if isClosed { throw LinkError.closed }
        nextId += 1
        let id = nextId
        return try await withCheckedThrowingContinuation { (c: CheckedContinuation<Reply, Error>) in
            waiter = Waiter(id: id, binary: binary, what: text ?? "reply", progress: .now, continuation: c)
            Task { await self.watchdog(id: id) }
            if let text {
                if ProcessInfo.processInfo.environment["OPENSCOPE_DEBUG"] != nil {
                    FileHandle.standardError.write(Data("TX \(text)\n".utf8))
                }
                do {
                    try transport.write(Data("\(text)\n".utf8))
                } catch {
                    needsResync = true
                    finish(.failure(error))
                    return
                }
            }
            pump()
        }
    }

    /// Drops stale bytes until the line has been quiet, then waits for a fresh
    /// *IDN? reply so the next answer belongs to the next command.
    @discardableResult
    public func resync() async throws -> String {
        let deadline = ContinuousClock.now + .seconds(3)
        decoder.clear()
        while ContinuousClock.now < deadline && ContinuousClock.now - lastRx < options.quiet {
            try? await Task.sleep(for: options.quiet / 3)
            decoder.clear()
        }
        decoder.clear()
        guard case .line(var line) = try await exchange(Cmd.idn, binary: false) else { throw LinkError.noResponse }
        while !line.hasPrefix("OpenScope,") {
            if ContinuousClock.now >= deadline { throw LinkError.noResponse }
            guard case .line(let next) = try await exchange(nil, binary: false) else { throw LinkError.noResponse }
            line = next
        }
        needsResync = false
        return line
    }

    private func acquire() async {
        if !busy {
            busy = true
            return
        }
        await withCheckedContinuation { queue.append($0) }
    }

    private func release() {
        if queue.isEmpty {
            busy = false
        } else {
            queue.removeFirst().resume()
        }
    }

    /// One command; the reply line ("ERR ..." lines come back as text).
    public func command(_ text: String) async throws -> String {
        _ = try Cmd.check(text)
        await acquire()
        defer { release() }
        if isClosed { throw LinkError.closed }
        if needsResync { try await resync() }
        guard case .line(let line) = try await exchange(text, binary: false) else { throw LinkError.noResponse }
        return line
    }

    /// One command answered by a "#<n><len>" block.
    public func block(_ text: String) async throws -> Data {
        _ = try Cmd.check(text)
        await acquire()
        defer { release() }
        if isClosed { throw LinkError.closed }
        if needsResync { try await resync() }
        guard case .block(let data) = try await exchange(text, binary: true) else { throw LinkError.noResponse }
        return data
    }

    private func shutdown() {
        guard !isClosed else { return }
        isClosed = true
        finish(.failure(LinkError.closed))
        let cb = onClose
        onClose = nil
        cb?()
    }

    public func close() {
        let wasOpen = !isClosed
        isClosed = true
        finish(.failure(LinkError.closed))
        onClose = nil
        if wasOpen { transport.close() }
    }
}
