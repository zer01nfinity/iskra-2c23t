// System: the meter (firmware, battery, load), its data logger, firmware
// updates through the flasher, and the local servers (HTTP API, SCPI, MQTT).
import AppKit
import OpenScopeCore
import SwiftUI

struct SystemView: View {
    var body: some View {
        ScrollView {
            HStack(alignment: .top, spacing: 14) {
                VStack(spacing: 14) {
                    DevicePanel()
                    DeviceLogPanel()
                    FirmwarePanel()
                }
                VStack(spacing: 14) {
                    APIPanel()
                    SCPIPanel()
                    MQTTPanel()
                }
            }
            .padding(16)
        }
    }
}

struct DevicePanel: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        let s = model.session
        Panel(L("Прилад", "Meter")) {
            Grid(alignment: .leading, horizontalSpacing: 16, verticalSpacing: 5) {
                row(L("Модель", "Model"), s.idn.map { "\($0.model) \($0.hw)" })
                row(L("Прошивка", "Firmware"), s.idn?.version)
                row(L("Порт", "Port"), s.connected ? s.portPath : nil)
                row(L("Показання", "Readings"), s.connected ? (s.streaming ? L("потік (MEAS:STREAM)", "stream (MEAS:STREAM)") : L("опитування", "polling")) : nil)
                if let sys = s.system {
                    row(L("Батарея", "Battery"), "\(sys.batteryPct)% · \(Units.si(Double(sys.batteryMv) / 1000, "V"))\(sys.charging ? L(" · заряджається", " · charging") : "")")
                    row(L("Завантаження CPU", "CPU load"), "\(Int(sys.loadPct))% (" + L("пік", "peak") + " \(Int(sys.peakPct))%)")
                    row(L("Рендер", "Render"), String(format: "%.1f ms", sys.renderMs))
                    if sys.frameMs > 0 { row(L("Кадр осцилографа", "Scope frame"), String(format: "%.0f ms", sys.frameMs)) }
                }
            }
            .font(.system(size: 12.5, design: .monospaced))
            HStack {
                Button(s.connected ? L("Відключити", "Disconnect") : L("Підключити", "Connect")) {
                    Task {
                        if s.connected { await s.disconnect() } else if !(await s.connect()) {
                            model.flash(s.lastError ?? L("Прилад не знайдено", "Meter not found"), error: true)
                        }
                    }
                }
                if let e = s.lastError, !s.connected {
                    Text(e).font(.caption).foregroundStyle(Theme.red).lineLimit(2)
                }
            }
        }
    }

    func row(_ k: String, _ v: String?) -> some View {
        GridRow {
            Text(k).foregroundStyle(.secondary)
            Text(v ?? "—").textSelection(.enabled)
        }
    }
}

struct DeviceLogPanel: View {
    @Environment(AppModel.self) private var model
    @State private var log: LogState?
    @State private var interval = 1

    var body: some View {
        Panel(L("Журнал на приладі", "Logger on the meter"), accent: Theme.amber) {
            Text(L("Прилад сам пише показання мультиметра у LOG_nn.CSV на свій диск (384 виміри на файл).",
                   "The meter writes the multimeter readings to LOG_nn.CSV on its drive (384 samples per file)."))
                .font(.caption).foregroundStyle(.secondary)
            HStack {
                Stepper(L("Інтервал: ", "Interval: ") + "\(interval) s", value: $interval, in: 1...3600)
                Spacer()
                Button(log?.active == true ? L("Стоп і зберегти", "Stop and save") : L("Почати", "Start")) {
                    Task {
                        do {
                            log = try await model.session.deviceLog(log?.active == true ? .stop : .start(interval))
                        } catch {
                            model.flash(error.localizedDescription, error: true)
                        }
                    }
                }
                .tint(log?.active == true ? Theme.red : nil)
            }
            if let log {
                Text(log.active ? L("пише: \(log.samples) вим., кожні \(log.intervalS) с", "recording: \(log.samples) samples every \(log.intervalS) s")
                     : L("вимкнено · файлів: \(log.files)", "off · files: \(log.files)"))
                    .font(.caption.monospacedDigit())
            }
        }
        .disabled(!model.session.caps.u8)
        .task(id: model.session.connected) {
            while !Task.isCancelled, model.session.connected, model.session.caps.u8 {
                log = try? await model.session.deviceLog(.status)
                try? await Task.sleep(for: .seconds(2))
            }
        }
    }
}

struct FirmwarePanel: View {
    @Environment(AppModel.self) private var model
    @State private var picked: (url: URL, info: FirmwareInfo)?

    var body: some View {
        Panel(L("Оновлення прошивки", "Firmware update"), accent: Theme.orange) {
            Text(L("Вибір образу з перевіркою (вектор скидання, стек, адреса, версія). Прошивальник scripts/flash_macos.py відкриється в Terminal: прилад сам перейде в режим оновлення, Touch ID підтверджуєте ви.",
                   "Pick an image (reset vector, stack, base and version are checked). The flasher scripts/flash_macos.py opens in Terminal: the meter enters update mode by itself, you approve Touch ID."))
                .font(.caption).foregroundStyle(.secondary)
            HStack {
                Button(L("Вибрати образ…", "Choose image…")) { pick() }
                if let p = picked {
                    Text("\(p.url.lastPathComponent)").font(.caption).lineLimit(1)
                }
            }
            if let p = picked {
                Text("\(p.info.version) · \(p.info.hw) · base 0x\(String(p.info.base, radix: 16, uppercase: true)) · \(p.info.size / 1024) KB")
                    .font(.caption.monospacedDigit())
                Button(L("Прошити", "Flash")) { flash(p.url) }
                    .buttonStyle(.borderedProminent)
                    .tint(Theme.orange)
            }
        }
    }

    static var repoRoot: URL? {
        // The app is built from apps/macos; the flasher lives in the repository.
        let candidates = [
            URL(fileURLWithPath: #filePath).deletingLastPathComponent().deletingLastPathComponent()
                .deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent(),
            FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("vibe-codding/OpenScope-2C23T"),
        ]
        return candidates.first { FileManager.default.fileExists(atPath: $0.appendingPathComponent("scripts/flash_macos.py").path) }
    }

    func pick() {
        let p = NSOpenPanel()
        p.allowedContentTypes = [.init(filenameExtension: "bin")!]
        if let root = Self.repoRoot { p.directoryURL = root.appendingPathComponent("dist") }
        guard p.runModal() == .OK, let url = p.url else { return }
        do {
            picked = (url, try FirmwareImage.inspect(try Data(contentsOf: url)))
        } catch {
            picked = nil
            model.flash(error.localizedDescription, error: true)
        }
    }

    func flash(_ image: URL) {
        guard let root = Self.repoRoot else {
            model.flash(L("Не знайдено scripts/flash_macos.py", "scripts/flash_macos.py not found"), error: true)
            return
        }
        Task {
            await model.session.disconnect()   // the flasher needs the port
            model.session.stopWatching()
            do {
                _ = try FlashLauncher(repoRoot: root).launch(image: image)
                model.flash(L("Прошивальник відкрито в Terminal", "The flasher opened in Terminal"))
            } catch {
                model.flash(error.localizedDescription, error: true)
            }
            try? await Task.sleep(for: .seconds(90))
            model.session.startWatching()
        }
    }
}

struct APIPanel: View {
    @Environment(AppModel.self) private var model
    @AppStorage("apiPort") private var port = 8765
    @AppStorage("apiControl") private var allowControl = false

    var body: some View {
        Panel(L("Локальний HTTP API", "Local HTTP API"), trailing: AnyView(
            Toggle("", isOn: Binding(get: { model.apiInfo != nil }, set: { on in Task { await toggle(on) } }))
                .toggleStyle(.switch).controlSize(.small).labelsHidden()
        )) {
            HStack {
                Text(L("Порт", "Port")).foregroundStyle(.secondary)
                TextField("8765", value: $port, format: .number.grouping(.never)).textFieldStyle(.roundedBorder).frame(width: 80)
                Toggle(L("дозволити керування", "allow control"), isOn: $allowControl)
            }
            .disabled(model.apiInfo != nil)
            if let info = model.apiInfo {
                LabeledContent("URL") { Text(info.url.absoluteString).textSelection(.enabled) }
                LabeledContent(L("Токен", "Token")) { Text(info.token).textSelection(.enabled).lineLimit(1) }
                Text("/api/state  /api/reading  /api/events (SSE)  /metrics (Prometheus)" + (allowControl ? "  POST /api/command" : ""))
                    .font(.caption.monospaced()).foregroundStyle(.secondary)
            }
            Text(L("Лише 127.0.0.1: Grafana, Home Assistant, скрипти на цьому Mac.", "127.0.0.1 only: Grafana, Home Assistant, scripts on this Mac."))
                .font(.caption2).foregroundStyle(.secondary)
        }
        .font(.callout)
    }

    func toggle(_ on: Bool) async {
        if !on {
            model.api.stop()
            model.apiInfo = nil
            return
        }
        do {
            model.apiInfo = try await model.api.start(port: UInt16(clamping: port), allowControl: allowControl)
        } catch {
            model.flash(error.localizedDescription, error: true)
        }
    }
}

struct SCPIPanel: View {
    @Environment(AppModel.self) private var model
    @AppStorage("scpiPort") private var port = 5025
    @AppStorage("scpiNetwork") private var network = false

    var body: some View {
        Panel(L("SCPI-сервер (PyVISA)", "SCPI server (PyVISA)"), trailing: AnyView(
            Toggle("", isOn: Binding(get: { model.scpiInfo != nil }, set: { on in Task { await toggle(on) } }))
                .toggleStyle(.switch).controlSize(.small).labelsHidden()
        )) {
            HStack {
                Text(L("Порт", "Port")).foregroundStyle(.secondary)
                TextField("5025", value: $port, format: .number.grouping(.never)).textFieldStyle(.roundedBorder).frame(width: 80)
                Toggle(L("доступ з мережі", "network access"), isOn: $network)
            }
            .disabled(model.scpiInfo != nil)
            if let info = model.scpiInfo {
                Text("TCPIP::\(info.host)::\(info.port)::SOCKET").font(.caption.monospaced()).textSelection(.enabled)
            }
            Text(L("Відповідь мають лише запити з «?», помилки — SYST:ERR?. BOOTLOADER заборонено.",
                   "Only queries (with “?”) are answered, errors via SYST:ERR?. BOOTLOADER is refused."))
                .font(.caption2).foregroundStyle(.secondary)
        }
        .font(.callout)
    }

    func toggle(_ on: Bool) async {
        if !on {
            model.scpi.stop()
            model.scpiInfo = nil
            return
        }
        do {
            model.scpiInfo = try await model.scpi.start(port: UInt16(clamping: port), network: network)
        } catch {
            model.flash(error.localizedDescription, error: true)
        }
    }
}

struct MQTTPanel: View {
    @Environment(AppModel.self) private var model
    @AppStorage("mqttHost") private var host = ""
    @AppStorage("mqttPort") private var port = 1883
    @AppStorage("mqttTLS") private var tls = false
    @AppStorage("mqttPrefix") private var prefix = "openscope"
    @AppStorage("mqttUser") private var user = ""
    @State private var password = ""   // not stored
    @State private var status: MQTTStatus?

    var body: some View {
        let running = status.map { $0.state != .off } ?? false
        Panel("MQTT", trailing: AnyView(
            Toggle("", isOn: Binding(get: { running }, set: { on in toggle(on) }))
                .toggleStyle(.switch).controlSize(.small).labelsHidden()
        )) {
            Grid(alignment: .leading, verticalSpacing: 6) {
                GridRow {
                    Text(L("Брокер", "Broker")).foregroundStyle(.secondary)
                    TextField("192.168.1.10", text: $host).textFieldStyle(.roundedBorder)
                    TextField("1883", value: $port, format: .number.grouping(.never)).textFieldStyle(.roundedBorder).frame(width: 70)
                }
                GridRow {
                    Text(L("Префікс", "Prefix")).foregroundStyle(.secondary)
                    TextField("openscope", text: $prefix).textFieldStyle(.roundedBorder)
                    Toggle("TLS", isOn: $tls)
                }
                GridRow {
                    Text(L("Логін", "User")).foregroundStyle(.secondary)
                    TextField("", text: $user).textFieldStyle(.roundedBorder)
                    SecureField(L("пароль", "password"), text: $password).textFieldStyle(.roundedBorder).frame(width: 110)
                }
            }
            .disabled(running)
            if let status {
                Text("\(status.state.rawValue)\(status.broker.isEmpty ? "" : " · \(status.broker)") · \(status.sent)\(status.error.isEmpty ? "" : " · \(status.error)")")
                    .font(.caption.monospacedDigit())
                    .foregroundStyle(status.error.isEmpty ? Color.secondary : Theme.red)
            }
            Text("\(prefix)/reading · \(prefix)/status · \(prefix)/online").font(.caption2.monospaced()).foregroundStyle(.secondary)
        }
        .font(.callout)
        .task {
            while !Task.isCancelled {
                status = model.mqtt.status
                try? await Task.sleep(for: .seconds(1))
            }
        }
    }

    func toggle(_ on: Bool) {
        if !on {
            model.mqtt.stop()
            status = model.mqtt.status
            return
        }
        do {
            status = try model.mqtt.start(MQTTConfig(host: host, port: UInt16(clamping: port), tls: tls, prefix: prefix,
                                                     username: user, password: password))
        } catch {
            model.flash(error.localizedDescription, error: true)
        }
    }
}
