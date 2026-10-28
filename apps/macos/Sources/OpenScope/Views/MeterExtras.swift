// Multimeter tools: histogram and Allan deviation charts, component sorting
// (firmware u9), threshold alarms, the CSV recorder and the battery test.
import Charts
import OpenScopeCore
import SwiftUI

struct HistogramChart: View {
    var samples: [MeterSample]

    var body: some View {
        let base = samples.last?.base ?? ""
        let values = samples.filter { $0.base == base }.map(\.v)
        if let h = Histogram(values) {
            VStack(alignment: .leading, spacing: 6) {
                Chart(Array(h.counts.enumerated()), id: \.offset) { i, n in
                    BarMark(x: .value("v", h.min + (Double(i) + 0.5) * h.width), y: .value("n", n), width: .automatic)
                        .foregroundStyle(Theme.amber.gradient)
                }
                .chartXAxis {
                    AxisMarks { v in
                        AxisGridLine()
                        AxisValueLabel { if let d = v.as(Double.self) { Text(Units.si(d, base)) } }
                    }
                }
                Text("n = \(h.n)   μ = \(Units.si(h.mean, base))   σ = \(Units.si(h.std, base))")
                    .font(.caption.monospacedDigit()).foregroundStyle(.secondary)
            }
        } else {
            Text(L("Замало показань", "Not enough readings")).foregroundStyle(.secondary).frame(maxWidth: .infinity, maxHeight: .infinity)
        }
    }
}

struct AllanChart: View {
    var samples: [MeterSample]

    var body: some View {
        let base = samples.last?.base ?? ""
        let s = samples.filter { $0.base == base }
        let times = s.map { $0.t / 1000 }
        let tau0 = Statistics.medianStep(times) ?? 1
        let pts = Statistics.allanDeviation(s.map(\.v), tau0: tau0)
        let drift = Drift(times: times, values: s.map(\.v))
        if pts.isEmpty {
            Text(L("Замало показань для девіації Аллана", "Not enough readings for the Allan deviation"))
                .foregroundStyle(.secondary).frame(maxWidth: .infinity, maxHeight: .infinity)
        } else {
            VStack(alignment: .leading, spacing: 6) {
                Chart(pts, id: \.tau) { p in
                    LineMark(x: .value("τ", p.tau), y: .value("σ", p.adev))
                        .foregroundStyle(Theme.amber)
                    PointMark(x: .value("τ", p.tau), y: .value("σ", p.adev))
                        .foregroundStyle(Theme.amber)
                }
                .chartXScale(type: .log)
                .chartYScale(type: .log)
                .chartXAxisLabel("τ, s")
                .chartYAxis {
                    AxisMarks(position: .leading) { v in
                        AxisGridLine()
                        AxisValueLabel { if let d = v.as(Double.self) { Text(Units.si(d, base, digits: 2)) } }
                    }
                }
                HStack {
                    Text("σ(τ)   τ₀ \(Units.si(tau0, "s"))")
                    if let d = drift {
                        Text(L("дрейф ", "drift ") + "\(Units.si(d.perHour, base))/" + L("год", "h"))
                    }
                }
                .font(.caption.monospacedDigit()).foregroundStyle(.secondary)
            }
        }
    }
}

struct MeterExtrasPanel: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        VStack(spacing: 14) {
            if model.session.caps.u9 { SortingPanel() }
            AlarmPanel()
            RecorderPanel()
            BatteryPanel()
        }
    }
}

/// Component sorting on the meter (u9): tolerance around the REL reference,
/// the nearest E24 / E96 value, the continuity break counter.
struct SortingPanel: View {
    @Environment(AppModel.self) private var model
    @State private var sort: SortState?
    @State private var eseries = ""
    @State private var breaks = ""
    @State private var tol = "5"

    var body: some View {
        let r = model.session.reading
        Panel(L("Сортування деталей", "Component sorting"), accent: Theme.green) {
            HStack {
                Picker(L("Допуск", "Tolerance"), selection: $tol) {
                    ForEach(["OFF", "0.5", "1", "2", "5", "10", "20"], id: \.self) { Text($0 == "OFF" ? L("вимк", "off") : "\($0) %").tag($0) }
                }
                .onChange(of: tol) { _, v in Task { await model.run(Cmd.tolerance(v)); await refresh() } }
            }
            if let sort, sort.verdict != "NONE" {
                HStack {
                    Text(sort.verdict == "PASS" ? L("ГОДЕН", "PASS") : sort.verdict == "LOW" ? L("МАЛО", "LOW") : L("БАГАТО", "HIGH"))
                        .font(.headline)
                        .padding(.horizontal, 10).padding(.vertical, 3)
                        .background(sort.verdict == "PASS" ? Theme.green : Theme.red, in: RoundedRectangle(cornerRadius: 5))
                        .foregroundStyle(.black)
                    Text("Δ \(sort.deviation ?? "—")").font(Theme.digits(16))
                }
            } else {
                Text(L("Увімкніть REL на еталонній деталі, потім прикладайте інші.",
                       "Turn REL on with a good part, then probe the others."))
                    .font(.caption).foregroundStyle(.secondary)
            }
            if !eseries.isEmpty { Text(eseries).font(Theme.digits(13)) }
            if !breaks.isEmpty { Text(L("Обриви: ", "Breaks: ") + breaks).font(Theme.digits(13)) }
        }
        .task(id: r?.value) { await refresh() }
    }

    func refresh() async {
        guard model.session.connected else { return }
        if let t = try? await model.session.send(Cmd.toleranceQuery) { sort = SortState(line: t) }
        let e = (try? await model.session.send(Cmd.eseries)) ?? "NONE"
        eseries = e == "NONE" ? "" : e.replacingOccurrences(of: "=", with: " ")
        let b = (try? await model.session.send(Cmd.breaks)) ?? "NONE"
        breaks = b == "NONE" ? "" : b
    }
}

struct AlarmPanel: View {
    @Environment(AppModel.self) private var model
    @State private var low = "4.9"
    @State private var high = "5.1"

    var body: some View {
        @Bindable var model = model
        Panel(L("Пороги", "Alarms"), accent: Theme.red, trailing: AnyView(
            Toggle("", isOn: Binding(get: { model.alarm.config.enabled }, set: { on in apply(on) }))
                .toggleStyle(.switch).controlSize(.small).labelsHidden()
        )) {
            HStack {
                VStack(alignment: .leading) {
                    Text(L("нижче за", "below")).font(.caption).foregroundStyle(.secondary)
                    TextField("4.9", text: $low).textFieldStyle(.roundedBorder)
                }
                VStack(alignment: .leading) {
                    Text(L("вище за", "above")).font(.caption).foregroundStyle(.secondary)
                    TextField("5.1", text: $high).textFieldStyle(.roundedBorder)
                }
            }
            .onSubmit { apply(model.alarm.config.enabled) }
            HStack {
                Toggle(L("звук", "sound"), isOn: $model.alarmSound)
                Toggle(L("сповіщення", "notification"), isOn: $model.alarmNotify)
            }
            .font(.caption)
            if model.alarm.config.enabled {
                Text(model.alarm.state == .ok ? L("у межах", "within limits") : model.alarm.state == .low ? L("НИЖЧЕ", "LOW") : L("ВИЩЕ", "HIGH"))
                    .font(.headline)
                    .foregroundStyle(model.alarm.state == .ok ? Theme.green : Theme.red)
                Text(L("Префікси: 4.9, 10k, 250m · величина береться з поточного показання.",
                       "Prefixes: 4.9, 10k, 250m · the quantity follows the current reading."))
                    .font(.caption2).foregroundStyle(.secondary)
            }
        }
    }

    func apply(_ on: Bool) {
        let base = model.session.reading?.baseUnit ?? ""
        model.alarm.configure { c in
            c.enabled = on
            c.low = Units.parseSi(low)
            c.high = Units.parseSi(high)
            c.base = base
        }
    }
}

struct RecorderPanel: View {
    @Environment(AppModel.self) private var model
    @State private var note = ""

    var body: some View {
        @Bindable var model = model
        Panel(L("Запис", "Recording"), accent: Theme.red) {
            HStack {
                Button {
                    model.recorder.toggle(now: Date().timeIntervalSince1970 * 1000)
                } label: {
                    Label(model.recorder.active ? L("Стоп", "Stop") : L("Записати", "Record"),
                          systemImage: model.recorder.active ? "stop.fill" : "record.circle")
                }
                .tint(model.recorder.active ? Theme.red : nil)
                Text("\(model.recorder.count) " + L("точок", "points") + " · \(BatteryTest.hms(Double(model.recorder.durationS())))")
                    .font(.caption.monospacedDigit()).foregroundStyle(.secondary)
            }
            HStack {
                TextField(L("нотатка", "note"), text: $note).textFieldStyle(.roundedBorder)
                    .onSubmit { mark() }
                Button(L("Мітка", "Mark"), action: mark).disabled(!model.recorder.active)
            }
            HStack {
                Button(L("Зберегти CSV", "Save CSV")) {
                    model.save(Data(model.recorder.csv.utf8), name: "openscope-\(Recorder.fileStamp()).csv", types: ["csv"])
                }
                .disabled(model.recorder.count == 0)
                Button(L("Очистити", "Clear")) { model.recorder.clear(now: Date().timeIntervalSince1970 * 1000) }
                    .disabled(model.recorder.count == 0)
            }
        }
    }

    func mark() {
        if model.recorder.mark(note) { note = "" }
    }
}

struct BatteryPanel: View {
    @Environment(AppModel.self) private var model
    @State private var mode = BatteryConfig.Mode.load
    @State private var load = 10.0
    @State private var cutoff = 3.0

    var body: some View {
        let b = model.battery
        Panel(L("Тест розряду батареї", "Battery discharge test"), accent: Theme.orange) {
            Picker("", selection: $mode) {
                Text(L("напруга на R", "voltage on R")).tag(BatteryConfig.Mode.load)
                Text(L("струм (A)", "current (A)")).tag(BatteryConfig.Mode.current)
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .disabled(b.active)
            HStack {
                if mode == .load {
                    Text("R, Ω").foregroundStyle(.secondary)
                    TextField("10", value: $load, format: .number).textFieldStyle(.roundedBorder).frame(width: 70)
                }
                Text(L("відсічка, В", "cut-off, V")).foregroundStyle(.secondary)
                TextField("3.0", value: $cutoff, format: .number).textFieldStyle(.roundedBorder).frame(width: 60)
            }
            .disabled(b.active)
            HStack {
                Button(b.active ? L("Стоп", "Stop") : L("Почати", "Start")) {
                    if model.battery.active {
                        model.battery.stop()
                    } else {
                        _ = model.battery.configure { c in
                            c.mode = mode
                            c.loadOhm = load
                            c.cutoffV = cutoff
                        }
                        do { try model.battery.begin(now: Date().timeIntervalSince1970 * 1000) } catch {
                            model.flash(error.localizedDescription, error: true)
                        }
                    }
                }
                .tint(b.active ? Theme.red : nil)
                Button("CSV") { model.save(Data(model.battery.csv.utf8), name: "battery.csv", types: ["csv"]) }
                    .disabled(b.rows.isEmpty)
            }
            if b.start != nil {
                Grid(alignment: .leading, verticalSpacing: 3) {
                    GridRow { Text("mAh").foregroundStyle(.secondary); Text(String(format: "%.1f", b.mAh)) }
                    GridRow { Text("Wh").foregroundStyle(.secondary); Text(String(format: "%.3f", b.wh)) }
                    if let last = b.last {
                        GridRow { Text("U").foregroundStyle(.secondary); Text(Units.si(last.volts, "V")) }
                        GridRow { Text("I").foregroundStyle(.secondary); Text(Units.si(last.amps, "A")) }
                    }
                    GridRow { Text(L("час", "time")).foregroundStyle(.secondary); Text(BatteryTest.hms(b.elapsedS(now: Date().timeIntervalSince1970 * 1000))) }
                }
                .font(Theme.digits(13))
                if b.done == .cutoff { Text(L("Досягнуто відсічки", "Cut-off reached")).foregroundStyle(Theme.green) }
            }
        }
    }
}
