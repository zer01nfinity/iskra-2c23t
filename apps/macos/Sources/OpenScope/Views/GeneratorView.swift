// Signal generator: waveform, frequency, amplitude, duty and the output,
// presets, the servo tester and the arbitrary-waveform upload.
import OpenScopeCore
import SwiftUI

struct GeneratorView: View {
    @Environment(AppModel.self) private var model
    @State private var gen: GenState?
    @State private var wave = "SINE"
    @State private var freq = "1"
    @State private var unit = 1e3
    @State private var amp = 3.3
    @State private var duty = 50.0

    static let presets: [(String, String, Double, Double, Double)] = [
        ("1 kHz SINE 1 Vpp", "SINE", 1000, 1.0, 50),
        ("50 Hz SINE", "SINE", 50, 3.3, 50),
        ("10 kHz SQUARE", "SQUARE", 10_000, 3.3, 50),
        ("PWM 25 kHz 30 %", "SQUARE", 25_000, 3.3, 30),
        ("1 MHz SINE", "SINE", 1_000_000, 3.3, 50),
        ("NOISE", "NOISE", 1000, 3.3, 50),
    ]

    var body: some View {
        HStack(alignment: .top, spacing: 14) {
            ScrollView {
                VStack(spacing: 14) {
                    waveformPanel
                    settingsPanel
                    ArbUploadPanel()
                }
            }
            ScrollView {
                VStack(spacing: 14) {
                    ServoPanel()
                    Panel(L("Підказка", "Hint")) {
                        Text(L("Зміни застосовуються кнопкою «Застосувати». Вихід генератора — роз’єм GEN на приладі; амплітуда від піку до піку до 3.3 В. Під час розгортки Bode генератор зайнятий.",
                               "Changes apply with “Apply”. The output is the GEN socket; amplitude peak to peak up to 3.3 V. The generator is busy during a Bode sweep."))
                            .font(.callout).foregroundStyle(.secondary)
                    }
                }
            }
            .frame(width: 330)
        }
        .padding(16)
        .task(id: model.session.connected) { await refresh() }
    }

    private var waveformPanel: some View {
        Panel(L("Форма", "Waveform"), accent: Theme.violet, trailing: AnyView(
            Text(gen.map { "\($0.wave) · \(formatHz($0.freqHz)) · \(String(format: "%.1f", $0.ampVolts)) Vpp" } ?? "")
                .font(.caption.monospacedDigit()).foregroundStyle(.secondary)
        )) {
            LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 6), count: 8), spacing: 6) {
                ForEach(Cmd.waves, id: \.self) { w in
                    Chip(title: w, on: wave == w, accent: Theme.violet) { wave = w }
                }
            }
        }
    }

    private var settingsPanel: some View {
        Panel(L("Параметри", "Settings"), accent: Theme.violet) {
            HStack(alignment: .bottom, spacing: 18) {
                VStack(alignment: .leading, spacing: 4) {
                    Text(L("Частота", "Frequency")).font(.caption).foregroundStyle(.secondary)
                    HStack {
                        TextField("1", text: $freq)
                            .font(Theme.digits(22))
                            .textFieldStyle(.roundedBorder)
                            .frame(width: 140)
                            .onSubmit { Task { await apply() } }
                        Picker("", selection: $unit) {
                            Text("Hz").tag(1.0)
                            Text("kHz").tag(1e3)
                            Text("MHz").tag(1e6)
                        }
                        .labelsHidden()
                        .frame(width: 80)
                    }
                }
                VStack(alignment: .leading, spacing: 4) {
                    Text(L("Амплітуда, Vpp", "Amplitude, Vpp")).font(.caption).foregroundStyle(.secondary)
                    HStack {
                        Slider(value: $amp, in: 0.1...3.3, step: 0.1).frame(width: 160)
                        Text(String(format: "%.1f", amp)).font(Theme.digits(20)).frame(width: 46)
                    }
                }
                VStack(alignment: .leading, spacing: 4) {
                    Text(L("Заповнення, %", "Duty, %")).font(.caption).foregroundStyle(.secondary)
                    HStack {
                        Slider(value: $duty, in: 1...100, step: 1).frame(width: 140)
                        Text("\(Int(duty))").font(Theme.digits(20)).frame(width: 40)
                    }
                }
                .disabled(!["SQUARE", "TRI", "SINK", "ARB"].contains(wave))
            }
            HStack(spacing: 10) {
                Button(L("Застосувати", "Apply")) { Task { await apply() } }
                    .buttonStyle(.borderedProminent)
                    .keyboardShortcut(.return, modifiers: .command)
                Button {
                    Task {
                        await model.run(Cmd.genOut(!(gen?.output ?? false)))
                        await refresh()
                    }
                } label: {
                    Label(gen?.output == true ? L("Вихід увімк.", "Output on") : L("Вихід вимк.", "Output off"),
                          systemImage: gen?.output == true ? "power.circle.fill" : "power.circle")
                }
                .tint(gen?.output == true ? Theme.green : .secondary)
                .buttonStyle(.bordered)
                Spacer()
            }
            Divider()
            HStack(spacing: 6) {
                ForEach(Self.presets, id: \.0) { p in
                    Button(p.0) {
                        wave = p.1
                        setFreq(p.2)
                        amp = p.3
                        duty = p.4
                        Task { await apply() }
                    }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
                }
            }
        }
        .disabled(!model.session.connected)
    }

    private func setFreq(_ hz: Double) {
        if hz >= 1e6 { unit = 1e6 } else if hz >= 1e3 { unit = 1e3 } else { unit = 1 }
        freq = Units.trimmed(hz / unit)
    }

    private func apply() async {
        guard let f = Double(freq.replacingOccurrences(of: ",", with: ".")), f > 0 else {
            model.flash(L("Частота — число", "Frequency must be a number"), error: true)
            return
        }
        let hz = f * unit
        guard (1...2_000_000).contains(hz) else {
            model.flash(L("Частота 1 Гц … 2 МГц", "Frequency 1 Hz … 2 MHz"), error: true)
            return
        }
        for c in [Cmd.genWave(wave), Cmd.genFreq(hz), Cmd.genAmp(amp), Cmd.genDuty(duty)] {
            guard await model.run(c) != nil else { return }
        }
        await refresh()
        model.flash(L("Застосовано", "Applied"))
    }

    private func refresh() async {
        guard model.session.connected, let g = try? await model.session.gen() else { return }
        gen = g
        wave = g.wave
        setFreq(g.freqHz)
        amp = g.ampVolts
        duty = Double(g.dutyPercent)
    }
}
