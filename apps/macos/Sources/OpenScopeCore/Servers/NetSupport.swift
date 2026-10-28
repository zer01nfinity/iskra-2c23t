// Shared plumbing for the local servers (HTTP API, SCPI socket, MQTT client):
// listener start-up, a FIFO gate that keeps one meter command in flight, the
// JSON shapes the servers publish, and error texts.
import Foundation
import Network

/// Errors from starting or configuring a server.
public enum ServerError: Error, Equatable, LocalizedError {
    /// The listener could not bind (port in use, no permission, ...).
    case listenFailed(String)
    /// A configuration value is out of range.
    case badConfig(String)

    public var errorDescription: String? {
        switch self {
        case .listenFailed(let s): return s
        case .badConfig(let s): return s
        }
    }
}

/// Human-readable text for any error: `LocalizedError.errorDescription`, a
/// readable form of `NWError`, or the type's description.
func errorText(_ error: Error) -> String {
    if let nw = error as? NWError { return nwErrorText(nw) }
    if let le = error as? LocalizedError, let d = le.errorDescription { return d }
    return String(describing: error)
}

func nwErrorText(_ error: NWError) -> String {
    switch error {
    case .posix(let code):
        return String(cString: strerror(code.rawValue)).lowercased()
    case .dns(let code):
        return "DNS lookup failed (\(code))"
    case .tls(let status):
        if let msg = SecCopyErrorMessageString(status, nil) as String? { return "TLS: \(msg)" }
        return "TLS error \(status)"
    @unknown default:
        return String(describing: error)
    }
}

/// Runs `body` on `queue`, synchronously, also when already on it.
final class QueueBox: @unchecked Sendable {
    let queue: DispatchQueue
    private let key = DispatchSpecificKey<UInt8>()

    init(label: String) {
        queue = DispatchQueue(label: label)
        queue.setSpecific(key: key, value: 1)
    }

    var isCurrent: Bool { DispatchQueue.getSpecific(key: key) != nil }

    func sync<T>(_ body: () throws -> T) rethrows -> T {
        if isCurrent { return try body() }
        return try queue.sync(execute: body)
    }

    func async(_ body: @escaping @Sendable () -> Void) {
        queue.async(execute: body)
    }
}

/// Starts `listener` on `queue` and waits until it is ready; returns the bound
/// port. A listener that fails or has to wait (port in use) is cancelled and
/// the error is thrown.
func startListener(_ listener: NWListener, queue: DispatchQueue,
                   onFailure: @escaping @Sendable (NWError) -> Void) async throws -> UInt16 {
    final class Once: @unchecked Sendable { var done = false }   // touched on `queue` only
    let once = Once()
    return try await withCheckedThrowingContinuation { (cont: CheckedContinuation<UInt16, Error>) in
        listener.stateUpdateHandler = { state in
            switch state {
            case .ready:
                guard !once.done else { return }
                once.done = true
                cont.resume(returning: listener.port?.rawValue ?? 0)
            case .failed(let e), .waiting(let e):
                if once.done {
                    onFailure(e)
                } else {
                    once.done = true
                    listener.cancel()
                    cont.resume(throwing: ServerError.listenFailed(nwErrorText(e)))
                }
            case .cancelled:
                if !once.done {
                    once.done = true
                    cont.resume(throwing: ServerError.listenFailed("cancelled"))
                }
            default:
                break
            }
        }
        listener.start(queue: queue)
    }
}

/// TCP parameters bound to `host` (nil: all interfaces) and `port` (0: any).
func listenerParameters(host: String?, port: UInt16) -> (NWParameters, NWEndpoint.Port) {
    let tcp = NWProtocolTCP.Options()
    tcp.noDelay = true
    let params = NWParameters(tls: nil, tcp: tcp)
    params.allowLocalEndpointReuse = true
    let nwPort = NWEndpoint.Port(rawValue: port) ?? .any
    if let host {
        params.requiredLocalEndpoint = .hostPort(host: NWEndpoint.Host(host), port: nwPort)
    }
    return (params, nwPort)
}

/// A FIFO async mutex: one meter command in flight for every client of every
/// server that shares it.
public actor SerialGate {
    private var busy = false
    private var waiters: [CheckedContinuation<Void, Never>] = []

    public init() {}

    private func acquire() async {
        if busy {
            await withCheckedContinuation { waiters.append($0) }
        } else {
            busy = true
        }
    }

    private func release() {
        if waiters.isEmpty {
            busy = false
        } else {
            waiters.removeFirst().resume()   // stays busy: ownership passes on
        }
    }

    /// Runs `operation` after everything queued before it has finished.
    public func run<T: Sendable>(_ operation: @Sendable () async throws -> T) async rethrows -> T {
        await acquire()
        defer { release() }
        return try await operation()
    }
}

// MARK: - JSON shapes

/// One multimeter reading as the servers publish it (HTTP API, SSE, MQTT):
/// `{"t": ms, "value", "unit", "mode", "flags", "dmm", "v": base value or null, "base", "stats"?}`.
public struct ReadingPayload: Codable, Equatable, Sendable {
    /// Milliseconds since 1970.
    public var t: Int64
    public var value: String
    public var unit: String
    public var mode: String
    public var flags: MeterFlags
    public var dmm: Bool
    /// The value in base units (V, A, Ω, F, °C); nil for OPEN / OL / text.
    public var v: Double?
    public var base: String
    public var stats: MeterStats?

    public init(_ reading: MeterReading, time: Date = Date()) {
        t = Int64((time.timeIntervalSince1970 * 1000).rounded())
        value = reading.value
        unit = reading.unit
        mode = reading.mode
        flags = reading.flags
        dmm = reading.dmm
        v = reading.baseValue.flatMap { $0.isFinite ? $0 : nil }
        base = reading.baseUnit
        stats = reading.stats
    }

    enum CodingKeys: String, CodingKey { case t, value, unit, mode, flags, dmm, v, base, stats }

    public func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(t, forKey: .t)
        try c.encode(value, forKey: .value)
        try c.encode(unit, forKey: .unit)
        try c.encode(mode, forKey: .mode)
        try c.encode(flags, forKey: .flags)
        try c.encode(dmm, forKey: .dmm)
        if let v, v.isFinite { try c.encode(v, forKey: .v) } else { try c.encodeNil(forKey: .v) }
        try c.encode(base, forKey: .base)
        try c.encodeIfPresent(stats, forKey: .stats)
    }
}

/// `/api/state`: `{"connected", "demo", "idn", "reading", "screen", "system"}` (nulls kept).
struct StatePayload: Encodable {
    var snapshot: DeviceSnapshot

    enum CodingKeys: String, CodingKey { case connected, demo, idn, reading, screen, system }

    func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(snapshot.connected, forKey: .connected)
        try c.encode(snapshot.demo, forKey: .demo)
        try c.encode(snapshot.idn, forKey: .idn)   // Optional.encode writes null
        try c.encode(snapshot.reading.map { ReadingPayload($0, time: snapshot.readingTime ?? Date()) }, forKey: .reading)
        try c.encode(snapshot.screen, forKey: .screen)
        try c.encode(snapshot.system, forKey: .system)
    }
}

/// `/api/reading`: `{"connected", "reading"}`.
struct ReadingResponse: Encodable {
    var snapshot: DeviceSnapshot

    enum CodingKeys: String, CodingKey { case connected, reading }

    func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(snapshot.connected, forKey: .connected)
        try c.encode(snapshot.reading.map { ReadingPayload($0, time: snapshot.readingTime ?? Date()) }, forKey: .reading)
    }
}

/// Compact JSON with sorted keys (stable output for tests and diffs).
func jsonData<T: Encodable>(_ value: T) -> Data {
    let enc = JSONEncoder()
    enc.outputFormatting = [.sortedKeys, .withoutEscapingSlashes]
    enc.nonConformingFloatEncodingStrategy = .convertToString(positiveInfinity: "Infinity",
                                                              negativeInfinity: "-Infinity", nan: "NaN")
    return (try? enc.encode(value)) ?? Data("null".utf8)
}

func jsonString<T: Encodable>(_ value: T) -> String {
    String(decoding: jsonData(value), as: UTF8.self)
}
