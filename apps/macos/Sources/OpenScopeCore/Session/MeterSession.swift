// Connection state machine and polling: off -> connecting -> on -> off.
// One connection attempt at a time. Firmware u8+ pushes readings
// (MEAS:STREAM); older firmware is polled with MEAS:ALL?. The session finds
// the meter by its USB ids and reconnects when it comes back.
import Foundation
import Observation

/// Thread-safe holder for the current link, so commands can be sent from any
/// task (servers, scripts) without hopping to the main actor.
final class LinkBox: @unchecked Sendable {
    private let lock = NSLock()
    private var link: Link?
    private var caps = Capabilities()

    func set(_ link: Link?, caps: Capabilities) {
        lock.lock()
        self.link = link
        self.caps = caps
        lock.unlock()
    }

    func get() -> (Link?, Capabilities) {
        lock.lock()
        defer { lock.unlock() }
        return (link, caps)
    }
}

/// Command access to whichever meter the session is connected to.
public final class SessionRunner: CommandRunner, @unchecked Sendable {
    fileprivate let box: LinkBox

    fileprivate init(box: LinkBox) {
        self.box = box
    }

    /// Sends a command; returns the reply, throws the ERR text.
    public func command(_ text: String) async throws -> String {
        guard let link = box.get().0 else { throw MeterError.notConnected }
        let reply = try await link.command(text)
        if isErrorReply(reply) {
            throw MeterError.device(String(reply.dropFirst(3)).trimmingCharacters(in: .whitespaces))
        }
        return reply
    }

    public func block(_ text: String) async throws -> Data {
        guard let link = box.get().0 else { throw MeterError.notConnected }
        do {
            return try await link.block(text)
        } catch let e as FrameError {
            throw MeterError.device(e.errorDescription ?? "error")
        }
    }

    public var capabilities: Capabilities { box.get().1 }
}

@MainActor
@Observable
public final class MeterSession {
    public enum State: String, Sendable {
        case off, connecting, on
    }

    public private(set) var state: State = .off
    public private(set) var idn: IDN?
    public private(set) var caps = Capabilities()
    public private(set) var screen = ""
    public private(set) var reading: MeterReading?
    public private(set) var readingTime: Date?
    public private(set) var system: SystemInfo?
    public private(set) var streaming = false
    public private(set) var portPath = ""
    public private(set) var lastError: String?
    /// Readings per second, smoothed.
    public private(set) var rate: Double = 0
    public var demo: Bool {
        didSet { if oldValue != demo { Task { await reconnect() } } }
    }

    /// Called on the main actor for every new reading (recorder, trend, alarms).
    @ObservationIgnored public var onReading: ((MeterReading, Date) -> Void)?
    @ObservationIgnored public var onLost: (() -> Void)?

    @ObservationIgnored private let box = LinkBox()
    @ObservationIgnored public let runner: SessionRunner
    @ObservationIgnored private var link: Link?
    @ObservationIgnored private var pollTask: Task<Void, Never>?
    @ObservationIgnored private var watchTask: Task<Void, Never>?
    @ObservationIgnored private var attempt: Task<Bool, Never>?
    @ObservationIgnored private var demoFirmware = DemoFirmware()
    @ObservationIgnored private let pollInterval: Duration
    @ObservationIgnored private var lastReadingAt: Date?

    public init(demo: Bool = false, pollInterval: Duration = .milliseconds(220)) {
        self.demo = demo
        self.pollInterval = pollInterval
        runner = SessionRunner(box: box)
    }

    public var connected: Bool { state == .on }

    public var snapshot: DeviceSnapshot {
        DeviceSnapshot(connected: connected, demo: demo, idn: idn, reading: connected ? reading : nil,
                       readingTime: readingTime, system: system, screen: screen)
    }

    /// The demo meter's firmware (DEMO:SIGNAL and tests).
    public var demoDevice: DemoFirmware { demoFirmware }

    /// Keeps looking for the meter while disconnected.
    public func startWatching() {
        guard watchTask == nil else { return }
        watchTask = Task { [weak self] in
            while !Task.isCancelled {
                guard let self else { return }
                if self.state == .off {
                    _ = await self.connect()
                }
                try? await Task.sleep(for: .milliseconds(1500))
            }
        }
    }

    public func stopWatching() {
        watchTask?.cancel()
        watchTask = nil
    }

    /// True when connected. Concurrent calls share one attempt.
    @discardableResult
    public func connect() async -> Bool {
        if state == .on { return true }
        if let attempt { return await attempt.value }
        let t = Task { await self.tryConnect() }
        attempt = t
        let ok = await t.value
        attempt = nil
        return ok
    }

    private func tryConnect() async -> Bool {
        let transport: ByteTransport
        if demo {
            transport = DemoTransport(firmware: demoFirmware)
            portPath = "demo"
        } else {
            guard let info = SerialPorts.findOpenScope() else { return false }
            transport = SerialPort(path: info.path)
            portPath = info.path
        }
        state = .connecting
        let link = Link(transport: transport)
        do {
            try await link.open(
                stream: { [weak self] line in
                    Task { @MainActor in self?.streamLine(line, from: link) }
                },
                closed: { [weak self] in
                    Task { @MainActor in self?.dropped(link, lost: true) }
                })
            guard let id = IDN(line: try await link.resync()) else {
                throw MeterError.protocolError("not an OpenScope device")
            }
            idn = id
            caps = Capabilities(id)
        } catch {
            await link.close()
            state = .off
            lastError = error.localizedDescription
            return false
        }
        self.link = link
        box.set(link, caps: caps)
        streaming = false
        if caps.u8 {
            streaming = ((try? await link.command(Cmd.stream(true))).map { !isErrorReply($0) }) ?? false
        }
        if caps.rawAndSys, let sys = try? await link.command(Cmd.sys) {
            system = SystemInfo(line: sys)
        }
        lastError = nil
        state = .on
        pollTask = Task { [weak self] in await self?.pollLoop(link) }
        return true
    }

    private func streamLine(_ line: String, from link: Link) {
        guard self.link === link, let r = MeterReading(measAll: line) else { return }
        deliver(r)
    }

    private func deliver(_ r: MeterReading) {
        let now = Date()
        if let last = lastReadingAt {
            let dt = now.timeIntervalSince(last)
            if dt > 0 { rate = rate == 0 ? 1 / dt : rate * 0.8 + 0.2 / dt }
        }
        lastReadingAt = now
        reading = r
        readingTime = now
        onReading?(r, now)
    }

    private func dropped(_ link: Link, lost: Bool) {
        guard self.link === link else { return }
        self.link = nil
        box.set(nil, caps: Capabilities())
        pollTask?.cancel()
        pollTask = nil
        idn = nil
        screen = ""
        reading = nil
        readingTime = nil
        system = nil
        streaming = false
        rate = 0
        lastReadingAt = nil
        state = .off
        if lost { onLost?() }
    }

    public func disconnect() async {
        guard let link else { return }
        dropped(link, lost: false)
        await link.close()
    }

    public func reconnect() async {
        await disconnect()
        demoFirmware = DemoFirmware()
        _ = await connect()
    }

    private func pollLoop(_ link: Link) async {
        var i = 0
        while !Task.isCancelled, self.link === link {
            let started = ContinuousClock.now
            do {
                if streaming {
                    // Readings arrive by themselves; the screen (and, off the
                    // multimeter, the "not on DMM" state) and SYS? are polled.
                    let s = try await link.command(Cmd.screen)
                    if !isErrorReply(s) && s != screen { screen = s }
                    // The firmware streams a reading only when it changes: off the
                    // multimeter, and when a steady value has been quiet for a
                    // second, ask for it.
                    let quiet = readingTime.map { Date().timeIntervalSince($0) > 1 } ?? true
                    if screen != "DMM" || quiet, let r = MeterReading(measAll: try await link.command(Cmd.measAll)) {
                        deliver(r)
                    }
                    if i % 20 == 0, let sys = SystemInfo(line: try await link.command(Cmd.sys)) {
                        system = sys
                    }
                    i += 1
                    try? await Task.sleep(until: started + .milliseconds(500))
                    continue
                }
                if i % 8 == 0 {
                    let s = try await link.command(Cmd.screen)
                    if !isErrorReply(s) && s != screen { screen = s }
                }
                if i % 40 == 0 && caps.rawAndSys, let sys = SystemInfo(line: try await link.command(Cmd.sys)) {
                    system = sys
                }
                if caps.measAll {
                    if let r = MeterReading(measAll: try await link.command(Cmd.measAll)) { deliver(r) }
                } else if let r = try await readLegacy(link) {
                    deliver(r)
                }
            } catch {
                if await link.isClosed { break }
                // timeouts: the link resynchronises itself
            }
            i += 1
            try? await Task.sleep(until: started + pollInterval)
        }
    }

    /// Firmware before u3: MEAS? + MEAS:STAT?.
    private func readLegacy(_ link: Link) async throws -> MeterReading? {
        guard var m = Replies.meas(try await link.command(Cmd.meas)) else { return nil }
        m.stats = Replies.stats(try await link.command(Cmd.stats))
        if m.mode.isEmpty { m.mode = try await link.command(Cmd.mode) }
        m.dmm = screen == "DMM"
        return m
    }

    // ---- commands ----

    @discardableResult
    public func send(_ text: String) async throws -> String {
        let reply = try await runner.command(text)
        if text.hasPrefix("SCREEN "), let s = text.split(separator: " ").last { screen = String(s) }
        return reply
    }

    public func block(_ text: String) async throws -> Data {
        try await runner.block(text)
    }

    /// The device screen; compressed transfer on u8+.
    public func screenshot() async throws -> RGBAImage {
        if caps.u8 { return try ScreenImage.decodeRLE565(try await block(Cmd.screenshotRle)) }
        return try ScreenImage.decodeBMP(try await block(Cmd.screenshot))
    }

    public func wave() async throws -> (capture: WaveCapture, csv: Data) {
        let data = try await block(Cmd.wave)
        guard let w = WaveCapture(csv: String(decoding: data, as: UTF8.self)) else {
            throw MeterError.protocolError("bad waveform data")
        }
        return (w, data)
    }

    public func bode() async throws -> (points: [BodePoint], csv: Data) {
        let data = try await block(Cmd.bode)
        return (BodePoint.parse(csv: String(decoding: data, as: UTF8.self)) ?? [], data)
    }

    public func gen() async throws -> GenState? {
        GenState(line: try await send(Cmd.gen))
    }

    public enum LogAction { case status, start(Int), stop }

    public func deviceLog(_ action: LogAction) async throws -> LogState? {
        switch action {
        case .start(let s): try await send(Cmd.logStart(s))
        case .stop: try await send(Cmd.logStop)
        case .status: break
        }
        return LogState(line: try await send(Cmd.log))
    }

    /// Arbitrary waveform upload (u9): 0..255 samples; `save` also stores it as
    /// ARB_nn.CSV on the meter's drive. Returns the saved name or "".
    public func uploadArb(_ bytes: [UInt8], save: Bool = false, progress: ((Double) -> Void)? = nil) async throws -> String {
        guard caps.u9 else { throw MeterError.protocolError("firmware u9 or newer needed") }
        let lines = try Cmd.arbUpload(bytes)
        for (k, line) in lines.enumerated() {
            try await send(line)
            progress?(Double(k + 1) / Double(lines.count))
        }
        guard save else { return "" }
        let reply = try await send(Cmd.arbSave)
        return reply.hasPrefix("OK") ? String(reply.dropFirst(2)).trimmingCharacters(in: .whitespaces) : reply
    }

    public func arb() async throws -> ArbState? {
        ArbState(line: try await send(Cmd.arb))
    }

    public func enterBootloader() async throws -> String {
        guard caps.bootloader else { throw MeterError.protocolError("unsupported on this hardware") }
        let reply = try await send(Cmd.bootloader)
        await disconnect()
        return reply
    }
}
