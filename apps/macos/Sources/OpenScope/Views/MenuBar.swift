// Menu-bar item (like PrintFarm): the reading next to the icon, and a panel
// with the connection, battery, the reading and quick controls.
import OpenScopeCore
import SwiftUI

struct MenuBarLabel: View {
    var model: AppModel

    var body: some View {
        let s = model.session
        if s.connected, s.screen == "DMM", let r = s.reading, !r.value.isEmpty {
            let d = describeReading(r)
            Image(systemName: "waveform.path.ecg")
            Text("\(short(d.text)) \(d.unit)\(r.flags.hold ? " H" : "")")
                .monospacedDigit()
        } else if s.connected {
            Image(systemName: "waveform.path.ecg")
            Text(s.screen == "SCOPE" ? "OSC" : s.screen)
        } else {
            Image(systemName: "waveform.path.ecg.rectangle")
        }
    }

    /// At most four significant digits, so the menu bar text stays narrow.
    func short(_ text: String) -> String {
        guard Units.isNumeric(text), let v = Double(text), text.contains(".") else { return text }
        let digits = text.filter(\.isNumber).drop { $0 == "0" }.count
        guard digits > 4 else { return text }
        let decimals = max(0, (text.split(separator: ".").last?.count ?? 0) - (digits - 4))
        return String(format: "%.\(decimals)f", v)
    }
}

struct MenuBarPanel: View {
    @Environment(AppModel.self) private var model
    @Environment(\.openWindow) private var openWindow
    @State private var gen: GenState?
    @State private var log: LogState?
    @State private var scopeRunning: Bool?
    @State private var freq = ""

    var body: some View {
        let s = model.session
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                Label("OpenScope", systemImage: "waveform.path.ecg").font(.system(size: 13, weight: .semibold))
                Spacer()
                ConnectionBadge(state: model.connectionState, text: model.connectionText)
            }
            if let idn = s.idn {
                HStack(spacing: 6) {
                    Text("\(idn.model) \(idn.hw) · \(idn.version)")
                    if let sys = s.system {
                        Text("· \(sys.batteryPct)%\(sys.charging ? " ⚡" : "")")
                    }
                }
                .font(.caption).foregroundStyle(.secondary).lineLimit(1)
            }
            reading
            if s.connected {
                Divider()
                screens
                if s.screen == "DMM" { dmm }
                generator
                quick
            } else {
                Text(L("Увімкніть прилад і під’єднайте USB — програма знайде його сама.",
                       "Switch the meter on and plug it in — the app finds it by itself."))
                    .font(.callout).foregroundStyle(.secondary)
            }
            Divider()
            HStack {
                Button(L("Відкрити OpenScope", "Open OpenScope")) {
                    openWindow(id: "main")
                    NSApp.activate(ignoringOtherApps: true)
                }
                Spacer()
                Button(L("Вийти", "Quit")) { NSApp.terminate(nil) }
            }
            .buttonStyle(.borderless)
        }
        .padding(14)
        .frame(width: 330)
        .task(id: s.connected) { await refresh() }
        .task(id: s.screen) { await refresh() }
    }

    private var reading: some View {
        let s = model.session
        let r = s.connected ? s.reading : nil
        let d = r.map(describeReading)
        return VStack(alignment: .trailing, spacing: 2) {
            HStack {
                Text(d?.title ?? "—").font(.caption.weight(.bold)).foregroundStyle(Theme.amber)
                Spacer()
                if let f = r?.flags {
                    Text([f.hold ? "HOLD" : nil, f.rel ? "REL" : nil, f.lock ? "LOCK" : nil].compactMap { $0 }.joined(separator: " "))
                        .font(.caption2.weight(.semibold)).foregroundStyle(Theme.cyan)
                }
            }
            HStack(alignment: .firstTextBaseline, spacing: 6) {
                Spacer()
                Text(d?.text ?? "----").font(Theme.digits(38, weight: .bold))
                    .foregroundStyle(toneColor(d?.tone))
                Text(d?.unit ?? "").font(.system(size: 17, weight: .bold)).foregroundStyle(Theme.amber)
            }
            if let r, !r.dmm {
                Text(L("на приладі інший екран", "another screen on the meter")).font(.caption2).foregroundStyle(Theme.cyan)
            }
        }
        .padding(10)
        .background(.background.secondary, in: RoundedRectangle(cornerRadius: 10))
        .overlay(alignment: .leading) { Rectangle().fill(Theme.amber).frame(width: 3).padding(.vertical, 6) }
    }

    private var screens: some View {
        Picker("", selection: Binding(get: { model.session.screen }, set: { v in Task { await model.run(Cmd.setScreen(v)) } })) {
            Text(L("Мультиметр", "Meter")).tag("DMM")
            Text(L("Осцилограф", "Scope")).tag("SCOPE")
            Text(L("Генератор", "Generator")).tag("GEN")
        }
        .pickerStyle(.segmented)
        .labelsHidden()
    }

    private var dmm: some View {
        let r = model.session.reading
        let modes: [(String, String)] = [("DCV", "V⎓"), ("ACV", "V~"), ("RES", "Ω"), ("DIODE", "▶|"),
                                         ("CAP", "⊣⊢"), ("TEMP", "°C"), ("DCMA", "mA"), ("AUTO", "AUTO")]
        return VStack(spacing: 5) {
            LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 5), count: 4), spacing: 5) {
                ForEach(modes, id: \.0) { m in
                    Chip(title: m.1, on: r?.mode == m.0) { Task { await model.run(Cmd.setMode(m.0)) } }
                }
            }
            HStack(spacing: 5) {
                Chip(title: "HOLD", on: r?.flags.hold == true, accent: Theme.cyan) {
                    Task { await model.run(Cmd.flag("HOLD", !(r?.flags.hold ?? false))) }
                }
                Chip(title: "REL", on: r?.flags.rel == true, accent: Theme.cyan) {
                    Task { await model.run(Cmd.flag("REL", !(r?.flags.rel ?? false))) }
                }
                Chip(title: L("ДІАПАЗОН", "RANGE"), on: r?.flags.lock == true, accent: Theme.cyan) {
                    Task { await model.run(Cmd.flag("LOCK", !(r?.flags.lock ?? false))) }
                }
                Chip(title: L("СКИНУТИ", "RESET"), on: false) { Task { await model.run(Cmd.statsReset) } }
            }
        }
    }

    private var generator: some View {
        VStack(alignment: .leading, spacing: 5) {
            Text(L("Генератор", "Generator") + (gen.map { "  \($0.wave) · \(formatHz($0.freqHz)) · \(String(format: "%.1f", $0.ampVolts)) V" } ?? ""))
                .font(.caption).foregroundStyle(.secondary)
            HStack(spacing: 5) {
                Chip(title: L("ВИХІД", "OUTPUT"), on: gen?.output == true, accent: Theme.violet) {
                    Task {
                        await model.run(Cmd.genOut(!(gen?.output ?? false)))
                        await refresh()
                    }
                }
                .frame(width: 80)
                Menu(gen?.wave ?? "SINE") {
                    ForEach(["SINE", "SQUARE", "TRI", "SAW", "NOISE", "DC"], id: \.self) { w in
                        Button(w) { Task { await model.run(Cmd.genWave(w)); await refresh() } }
                    }
                }
                .frame(width: 90)
                TextField("1k", text: $freq)
                    .textFieldStyle(.roundedBorder)
                    .onSubmit { applyFreq() }
                Button("OK", action: applyFreq)
            }
        }
    }

    private var quick: some View {
        HStack(spacing: 5) {
            if model.session.screen == "SCOPE" {
                Chip(title: scopeRunning == true ? "▶ RUN" : "■ STOP", on: scopeRunning == true, accent: Theme.cyan) {
                    Task {
                        await model.run(Cmd.scopeRun(!(scopeRunning ?? false)))
                        await refresh()
                    }
                }
            }
            if model.session.caps.u8 {
                Chip(title: log?.active == true ? "● REC \(log?.samples ?? 0)" : L("ЗАПИС", "LOG"), on: log?.active == true,
                     accent: Theme.red) {
                    Task {
                        _ = try? await model.session.deviceLog(log?.active == true ? .stop : .start(1))
                        await refresh()
                    }
                }
            }
        }
    }

    private func applyFreq() {
        let f = freq.trimmingCharacters(in: .whitespaces)
        guard !f.isEmpty else { return }
        guard f.wholeMatch(of: /\d{1,7}(\.\d{1,3})?[kKM]?/) != nil else {
            model.flash(L("частота: 1…2000000, можна 1k, 2.5M", "frequency: 1…2000000, 1k, 2.5M allowed"), error: true)
            return
        }
        Task {
            await model.run("GEN:FREQ \(f)")
            await refresh()
        }
    }

    private func refresh() async {
        let s = model.session
        guard s.connected else {
            gen = nil
            log = nil
            scopeRunning = nil
            return
        }
        gen = try? await s.gen()
        if s.caps.u8 { log = try? await s.deviceLog(.status) }
        if s.screen == "SCOPE" { scopeRunning = (try? await s.send(Cmd.scopeRunQuery)) == "1" }
    }
}

func formatHz(_ hz: Double) -> String {
    Units.si(hz, "Hz", digits: 6)
}

@MainActor
func toneColor(_ tone: MeterTone?) -> Color {
    switch tone {
    case .danger: return Theme.red
    case .warn: return Theme.yellow
    case .held: return .secondary
    case .ok: return Theme.green
    default: return .primary
    }
}
