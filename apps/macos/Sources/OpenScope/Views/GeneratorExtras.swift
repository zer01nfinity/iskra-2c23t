// Generator tools: servo tester and arbitrary-waveform upload (LTspice PWL
// or CSV -> ARB:LOAD on firmware u9).
import AppKit
import Charts
import OpenScopeCore
import SwiftUI

struct ServoPanel: View {
    @Environment(AppModel.self) private var model
    @State private var pulse = Servo.centerMs
    @State private var on = false
    @State private var sweeping = false

    var body: some View {
        let s = Servo.settings(pulseMs: pulse)
        Panel(L("Тестер серво", "Servo tester"), accent: Theme.violet, trailing: AnyView(
            Toggle("", isOn: $on).toggleStyle(.switch).controlSize(.small).labelsHidden()
        )) {
            HStack {
                Slider(value: $pulse, in: Servo.minMs...Servo.maxMs, step: 0.01) { editing in
                    if !editing { Task { await apply() } }
                }
                Text(String(format: "%.2f ms", pulse)).font(Theme.digits(16)).frame(width: 84)
            }
            HStack {
                Button("1.0 ms") { pulse = 1.0; Task { await apply() } }
                Button(L("центр", "center")) { pulse = Servo.centerMs; Task { await apply() } }
                Button("2.0 ms") { pulse = 2.0; Task { await apply() } }
                Toggle(L("качання", "sweep"), isOn: $sweeping).toggleStyle(.button)
            }
            .controlSize(.small)
            if let s {
                Text("\(s.freqHz) Hz · \(s.duty) % · \(String(format: "%.0f µs (±%.0f µs)", s.pulseMs * 1000, s.errorUs))")
                    .font(.caption.monospacedDigit()).foregroundStyle(.secondary)
            }
            Text(L("Імпульс 0.5–2.5 мс; частота кадрів 40–60 Гц підбирається так, щоб імпульс був точним при цілому заповненні. Сигнал серво — з GEN, мінус — спільний.",
                   "Pulse 0.5–2.5 ms; the frame rate (40–60 Hz) is chosen so the pulse is exact with a whole-percent duty. Servo signal from GEN, common ground."))
                .font(.caption2).foregroundStyle(.secondary)
        }
        .disabled(!model.session.connected)
        .onChange(of: on) { _, v in
            Task {
                if v { await apply() }
                await model.run(Cmd.genOut(v))
            }
        }
        .task(id: sweeping) {
            guard sweeping else { return }
            let t0 = Date()
            while !Task.isCancelled, sweeping {
                pulse = Servo.sweepPulse(t: Date().timeIntervalSince(t0))
                await apply()
                try? await Task.sleep(for: .milliseconds(200))
            }
        }
    }

    func apply() async {
        guard on, let s = Servo.settings(pulseMs: pulse) else { return }
        for c in [Cmd.genWave("SQUARE"), Cmd.genFreq(Double(s.freqHz)), Cmd.genDuty(Double(s.duty))] {
            guard await model.run(c) != nil else { return }
        }
    }
}

struct ArbUploadPanel: View {
    @Environment(AppModel.self) private var model
    @State private var name = ""
    @State private var points: [PWLPoint] = []
    @State private var n = PWL.arbDefault
    @State private var freqFromFile = true
    @State private var saveToDrive = false
    @State private var progress: Double?

    var body: some View {
        let values = points.isEmpty ? [] : PWL.resample(points, n: n)
        let arb = PWL.toArbBytes(values)
        Panel(L("Довільна форма (ARB)", "Arbitrary waveform (ARB)"), accent: Theme.violet) {
            Text(L("LTspice PWL або CSV (один стовпець — відліки, два — час і значення) → буфер ARB генератора. Потрібна прошивка u9.",
                   "LTspice PWL or CSV (one column: samples, two: time and value) → the generator's ARB buffer. Needs firmware u9."))
                .font(.caption).foregroundStyle(.secondary)
            HStack(alignment: .top, spacing: 14) {
                Chart(Array(arb.bytes.enumerated()), id: \.offset) { i, b in
                    LineMark(x: .value("i", i), y: .value("v", Int(b))).foregroundStyle(Theme.violet)
                }
                .chartYScale(domain: 0...255)
                .chartXAxis(.hidden)
                .chartYAxis(.hidden)
                .frame(height: 110)
                .overlay { if points.isEmpty { Text(L("Виберіть файл", "Choose a file")).foregroundStyle(.secondary) } }
                VStack(alignment: .leading, spacing: 6) {
                    Picker(L("Точок", "Points"), selection: $n) {
                        ForEach([256, 512, 1024, 2048], id: \.self) { Text("\($0)").tag($0) }
                    }
                    .frame(width: 160)
                    Toggle(L("частота з файлу", "frequency from the file"), isOn: $freqFromFile)
                    Toggle(L("зберегти на диск приладу", "save to the meter's drive"), isOn: $saveToDrive)
                }
            }
            HStack {
                Button(L("Файл…", "File…")) { pick() }
                Text(name).font(.caption).foregroundStyle(.secondary).lineLimit(1)
                Spacer()
                if let progress { ProgressView(value: progress).frame(width: 100) }
                Button(L("Завантажити", "Upload")) { Task { await upload(arb.bytes) } }
                    .buttonStyle(.borderedProminent)
                    .disabled(points.isEmpty || !model.session.caps.u9 || progress != nil)
            }
        }
    }

    func pick() {
        let p = NSOpenPanel()
        p.allowedContentTypes = [.commaSeparatedText, .plainText, .init(filenameExtension: "pwl")!].compactMap { $0 }
        guard p.runModal() == .OK, let url = p.url, let text = try? String(contentsOf: url, encoding: .utf8) else { return }
        do {
            points = url.pathExtension.lowercased() == "csv" ? try PWL.fromCsv(text) : try PWL.fromPwl(text)
            name = url.lastPathComponent
        } catch {
            model.flash(error.localizedDescription, error: true)
        }
    }

    func upload(_ bytes: [UInt8]) async {
        progress = 0
        defer { progress = nil }
        do {
            let saved = try await model.session.uploadArb(bytes, save: saveToDrive) { p in progress = p }
            if freqFromFile, let period = PWL.periodOf(points), period > 0 {
                await model.run(Cmd.genFreq(min(2_000_000, max(1, 1 / period))))
            }
            model.flash(L("Форму завантажено", "Waveform uploaded") + (saved.isEmpty ? "" : " · \(saved)"))
        } catch {
            model.flash(error.localizedDescription, error: true)
        }
    }
}
