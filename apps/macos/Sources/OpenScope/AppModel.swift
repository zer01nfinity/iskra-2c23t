// The app's state: the meter session, the reading history the charts and the
// recorder use, the selected section and short status messages.
import AppKit
import Foundation
import Observation
import OpenScopeCore
import SwiftUI
import UserNotifications

enum Section: String, CaseIterable, Identifiable {
    case dmm, scope, gen, panel, tests, system

    var id: String { rawValue }

    @MainActor var title: String {
        switch self {
        case .dmm: return L("Мультиметр", "Multimeter")
        case .scope: return L("Осцилограф", "Oscilloscope")
        case .gen: return L("Генератор", "Generator")
        case .panel: return L("Панель", "Front panel")
        case .tests: return L("Тести", "Tests")
        case .system: return L("Система", "System")
        }
    }

    var icon: String {
        switch self {
        case .dmm: return "gauge.with.dots.needle.33percent"
        case .scope: return "waveform.path.ecg"
        case .gen: return "waveform"
        case .panel: return "rectangle.and.hand.point.up.left"
        case .tests: return "checklist"
        case .system: return "cpu"
        }
    }

    var accent: Color {
        switch self {
        case .dmm: return Theme.amber
        case .scope: return Theme.cyan
        case .gen: return Theme.violet
        case .panel, .tests, .system: return Theme.orange
        }
    }

    /// The meter screen that goes with this section, if any.
    var deviceScreen: String? {
        switch self {
        case .dmm: return "DMM"
        case .scope: return "SCOPE"
        case .gen: return "GEN"
        default: return nil
        }
    }

    static func forDeviceScreen(_ s: String) -> Section? {
        allCases.first { $0.deviceScreen == s }
    }
}

@MainActor
@Observable
final class AppModel {
    static let shared = AppModel()

    let session: MeterSession
    /// Opens the main window again after it was closed (set by the window's view).
    @ObservationIgnored var openMainWindow: (() -> Void)?
    var section: Section = .dmm {
        didSet {
            guard section != oldValue, let screen = section.deviceScreen, session.connected,
                  session.screen != screen, !followingDevice else { return }
            Task { await run(Cmd.setScreen(screen)) }
        }
    }
    /// History of numeric readings (newest last), for the trend and statistics.
    private(set) var samples: [MeterSample] = []
    var message: (text: String, error: Bool)?
    var lang: String {
        get { Localization.shared.code }
        set { Localization.shared.code = newValue }
    }
    var demo: Bool {
        didSet {
            UserDefaults.standard.set(demo, forKey: "demo")
            session.demo = demo
        }
    }

    // Multimeter tools fed by every reading.
    var alarm = Alarm()
    var alarmSound = true
    var alarmNotify = true
    var recorder = Recorder()
    var battery = BatteryTest()

    // Local servers (System section).
    @ObservationIgnored lazy var api = LocalAPIServer(getSnapshot: { [weak self] in
        MainActor.assumeIsolated { self?.session.snapshot } ?? DeviceSnapshot()
    }, runner: session.runner)
    @ObservationIgnored lazy var scpi = SCPIServer(runner: session.runner)
    @ObservationIgnored let mqtt = MQTTPublisher()
    var apiInfo: (url: URL, token: String)?
    var scpiInfo: (host: String, port: UInt16)?
    @ObservationIgnored private var lastMqttStatus = ""

    @ObservationIgnored private var followingDevice = false
    @ObservationIgnored private var lastScreen = ""
    @ObservationIgnored private var messageTask: Task<Void, Never>?
    @ObservationIgnored var readingObservers: [(MeterReading, MeterSample?) -> Void] = []
    static let maxSamples = 36_000

    init() {
        let demo = UserDefaults.standard.bool(forKey: "demo") || CommandLine.arguments.contains("--demo")
        self.demo = demo
        session = MeterSession(demo: demo)
        session.onReading = { [weak self] r, t in self?.received(r, at: t) }
        session.onLost = { [weak self] in self?.flash(L("Прилад відключився", "The meter disconnected"), error: true) }
        session.startWatching()
        if let sec = argValue("section").flatMap(Section.init(rawValue:)) { section = sec }
        if let l = argValue("lang"), AppStrings.languages.contains(where: { $0.code == l }) { lang = l }
        Task { [weak self] in await self?.followDeviceScreen() }
    }

    private func received(_ r: MeterReading, at t: Date) {
        let sample = MeterSample(reading: r, t: t.timeIntervalSince1970 * 1000)
        if let sample {
            samples.append(sample)
            if samples.count > Self.maxSamples { samples.removeFirst(samples.count - Self.maxSamples) }
        }
        if recorder.active { recorder.add(sample) }
        if let change = alarm.update(sample), change != .ok { alarmFired(change, r) }
        if battery.active, let end = battery.add(sample), end == .cutoff {
            notify(L("Тест батареї завершено", "Battery test finished"),
                   String(format: "%.0f mAh · %.2f Wh", battery.mAh, battery.wh))
        }
        if apiInfo != nil { api.broadcast(r, at: t) }
        _ = mqtt.reading(r, at: t)
        let status = "\(session.connected) \(session.screen) \(session.system?.batteryPct ?? -1)"
        if status != lastMqttStatus, mqtt.statusUpdate(session.snapshot) { lastMqttStatus = status }
        for o in readingObservers { o(r, sample) }
    }

    private func alarmFired(_ state: Alarm.State, _ r: MeterReading) {
        let d = describeReading(r)
        let what = state == .low ? L("нижче порогу", "below the limit") : L("вище порогу", "above the limit")
        if alarmSound { NSSound(named: "Funk")?.play() }
        if alarmNotify { notify("OpenScope: \(d.text) \(d.unit)", what) }
    }

    func notify(_ title: String, _ body: String) {
        guard Bundle.main.bundleIdentifier != nil else { return }   // `swift run` has no bundle
        let c = UNUserNotificationCenter.current()
        c.requestAuthorization(options: [.alert, .sound]) { ok, _ in
            guard ok else { return }
            let content = UNMutableNotificationContent()
            content.title = title
            content.body = body
            c.add(UNNotificationRequest(identifier: UUID().uuidString, content: content, trigger: nil))
        }
    }

    func clearHistory() { samples.removeAll() }

    /// When the meter's own screen changes (keys pressed on it), follow it.
    private func followDeviceScreen() async {
        while true {
            try? await Task.sleep(for: .milliseconds(300))
            let s = session.screen
            if s != lastScreen {
                let first = lastScreen.isEmpty
                lastScreen = s
                if first, !s.isEmpty, let mine = section.deviceScreen, mine != s {
                    // just connected: the meter follows the section open in the app
                    await run(Cmd.setScreen(mine))
                    lastScreen = mine
                } else if let sec = Section.forDeviceScreen(s), sec != section, section.deviceScreen != nil {
                    followingDevice = true
                    section = sec
                    followingDevice = false
                }
            }
        }
    }

    /// Runs a command; errors become a short message instead of a throw.
    @discardableResult
    func run(_ command: String) async -> String? {
        do {
            return try await session.send(command)
        } catch {
            flash(error.localizedDescription, error: true)
            return nil
        }
    }

    func flash(_ text: String, error: Bool = false) {
        message = (text, error)
        messageTask?.cancel()
        messageTask = Task { [weak self] in
            try? await Task.sleep(for: .seconds(error ? 5 : 3))
            if !Task.isCancelled { self?.message = nil }
        }
    }

    var connectionState: MeterSessionState {
        switch session.state {
        case .on: return session.demo ? .demo : .on
        case .connecting: return .connecting
        case .off: return .off
        }
    }

    var connectionText: String {
        switch session.state {
        case .on: return session.demo ? L("Демо-прилад", "Demo meter") : L("Прилад підключено", "Meter connected")
        case .connecting: return L("Підключення…", "Connecting…")
        case .off: return L("Прилад не підключено", "No meter")
        }
    }

    /// Saves bytes through the standard save panel.
    func save(_ data: Data, name: String, types: [String]) {
        let panel = NSSavePanel()
        panel.nameFieldStringValue = name
        panel.allowedContentTypes = types.compactMap { .init(filenameExtension: $0) }
        panel.canCreateDirectories = true
        guard panel.runModal() == .OK, let url = panel.url else { return }
        do {
            try data.write(to: url)
            flash(L("Збережено: ", "Saved: ") + url.lastPathComponent)
        } catch {
            flash(error.localizedDescription, error: true)
        }
    }
}
