// Multimeter: the big reading, the functions, HOLD / REL / range, the meter's
// statistics, the trend (and histogram / Allan deviation), alarms and the
// recorder.
import Charts
import OpenScopeCore
import SwiftUI

struct MeterMode: Identifiable {
    let id: String
    let symbol: String
    let uk: String
    let en: String

    @MainActor var subtitle: String { L(uk, en) }

    static let all: [MeterMode] = [
        MeterMode(id: "AUTO", symbol: "AUTO", uk: "авто", en: "auto"),
        MeterMode(id: "DCV", symbol: "V⎓", uk: "пост. U", en: "DC volts"),
        MeterMode(id: "ACV", symbol: "V∿", uk: "змін. U", en: "AC volts"),
        MeterMode(id: "RES", symbol: "Ω", uk: "опір", en: "ohms"),
        MeterMode(id: "DIODE", symbol: "▶|", uk: "діод", en: "diode"),
        MeterMode(id: "CAP", symbol: "⊣⊢", uk: "ємність", en: "capacitance"),
        MeterMode(id: "LIVE", symbol: "L", uk: "фаза", en: "live wire"),
        MeterMode(id: "TEMP", symbol: "°C", uk: "темп.", en: "temperature"),
        MeterMode(id: "DCMA", symbol: "mA⎓", uk: "пост. mA", en: "DC mA"),
        MeterMode(id: "ACMA", symbol: "mA∿", uk: "змін. mA", en: "AC mA"),
        MeterMode(id: "DC10A", symbol: "10A⎓", uk: "пост. 10A", en: "DC 10 A"),
        MeterMode(id: "AC10A", symbol: "10A∿", uk: "змін. 10A", en: "AC 10 A"),
    ]
}

struct MultimeterView: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        HStack(alignment: .top, spacing: 14) {
            VStack(spacing: 14) {
                ReadoutPanel()
                MeterChartPanel()
            }
            ScrollView {
                VStack(spacing: 14) {
                    FunctionsPanel()
                    ControlsPanel()
                    StatsPanel()
                    MeterExtrasPanel()
                }
            }
            .frame(width: 330)
        }
        .padding(16)
    }
}

struct ReadoutPanel: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        let s = model.session
        let r = s.connected ? s.reading : nil
        let d = r.map(describeReading)
        Panel {
            VStack(alignment: .leading, spacing: 8) {
                HStack(alignment: .firstTextBaseline) {
                    Text(d?.title ?? "—")
                        .font(.system(size: 28, weight: .bold, design: .monospaced))
                        .foregroundStyle(Theme.amber)
                    Spacer()
                    Text(r?.flags.lock == true ? L("ДІАПАЗОН ЗАФІКСОВАНО", "RANGE LOCKED") : L("АВТОДІАПАЗОН", "AUTO RANGE"))
                        .font(.caption.weight(.semibold)).tracking(1).foregroundStyle(.secondary)
                }
                if let alert = d?.alert {
                    Button {
                        if alert.key == .notDmm { Task { await model.run(Cmd.setScreen("DMM")) } }
                    } label: {
                        Text(Keys.text(alert.key.rawValue))
                            .font(.callout.weight(.semibold))
                            .padding(.horizontal, 10).padding(.vertical, 4)
                            .background(alert.level == .danger ? Theme.red : Theme.yellow, in: RoundedRectangle(cornerRadius: 5))
                            .foregroundStyle(.black)
                    }
                    .buttonStyle(.plain)
                }
                HStack(alignment: .firstTextBaseline, spacing: 12) {
                    Spacer()
                    Text(d?.text ?? "----")
                        .font(Theme.digits(112, weight: .bold))
                        .minimumScaleFactor(0.4)
                        .lineLimit(1)
                        .foregroundStyle(toneColor(d?.tone))
                        .contentTransition(.numericText())
                    Text(d?.unit ?? "")
                        .font(.system(size: 44, weight: .bold))
                        .foregroundStyle(Theme.amber)
                }
                .frame(minHeight: 140)
                HStack {
                    Text(auxText(d?.aux) ?? "")
                        .font(.callout).foregroundStyle(Theme.cyan)
                    Spacer()
                    Text(String(format: L("%.1f вим./с", "%.1f rdg/s"), s.rate))
                        .font(.caption.monospacedDigit()).foregroundStyle(.secondary)
                }
            }
        }
        .overlay(alignment: .leading) {
            RoundedRectangle(cornerRadius: 2).fill(Theme.amber).frame(width: 4).padding(.vertical, 12)
        }
        .animation(.snappy(duration: 0.15), value: d?.text)
    }

    func auxText(_ aux: MeterAux?) -> String? {
        switch aux {
        case .db(let dbv, let dbu)?: return String(format: "%.2f dBV   %.2f dBu", dbv, dbu)
        case let a?: return Keys.text(a.key)
        case nil: return nil
        }
    }
}

struct FunctionsPanel: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        let mode = model.session.reading?.mode
        Panel(L("Функція", "Function")) {
            LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 6), count: 4), spacing: 6) {
                ForEach(MeterMode.all) { m in
                    Chip(title: m.symbol, subtitle: m.subtitle, on: mode == m.id) {
                        Task { await model.run(Cmd.setMode(m.id)) }
                    }
                }
            }
            .disabled(!model.session.connected)
        }
    }
}

struct ControlsPanel: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        let f = model.session.reading?.flags ?? MeterFlags()
        Panel(L("Керування", "Controls")) {
            HStack(spacing: 6) {
                Chip(title: L("ФІКСАЦІЯ", "HOLD"), on: f.hold, accent: Theme.cyan) {
                    Task { await model.run(Cmd.flag("HOLD", !f.hold)) }
                }
                Chip(title: L("ВІДНОСНО", "REL"), on: f.rel, accent: Theme.cyan) {
                    Task { await model.run(Cmd.flag("REL", !f.rel)) }
                }
                Chip(title: L("ДІАПАЗОН", "RANGE"), on: f.lock, accent: Theme.cyan) {
                    Task { await model.run(Cmd.flag("LOCK", !f.lock)) }
                }
            }
            .disabled(!model.session.connected)
        }
    }
}

struct StatsPanel: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        let st = model.session.reading?.stats
        let unit = st.map { Units.info($0.unit).text } ?? ""
        Panel(L("Статистика", "Statistics"), trailing: AnyView(
            Button(L("скинути", "reset")) { Task { await model.run(Cmd.statsReset) } }
                .buttonStyle(.link).font(.caption).disabled(!model.session.connected)
        )) {
            Grid(alignment: .leading, horizontalSpacing: 14, verticalSpacing: 6) {
                GridRow {
                    stat(L("МІН", "MIN"), st?.min, unit)
                    stat(L("СЕР", "AVG"), st?.avg, unit)
                }
                GridRow {
                    stat(L("МАКС", "MAX"), st?.max, unit)
                    stat("N", st.map { "\($0.count)" }, "")
                }
            }
        }
    }

    func stat(_ label: String, _ value: String?, _ unit: String) -> some View {
        HStack(alignment: .firstTextBaseline) {
            Text(label).font(.caption).foregroundStyle(.secondary)
            Spacer()
            Text(value.map { "\($0) \(unit)" } ?? "—").font(Theme.digits(17))
        }
        .frame(maxWidth: .infinity)
    }
}

/// Trend of the readings (and the analysis charts) with a time window.
struct MeterChartPanel: View {
    @Environment(AppModel.self) private var model
    @State private var window: Double = 120
    @State private var kind = ChartKind.trend

    enum ChartKind: String, CaseIterable {
        case trend, histogram, allan
    }

    var body: some View {
        let samples = visible
        Panel(nil, trailing: nil) {
            HStack {
                Picker("", selection: $kind) {
                    Text(L("Тренд", "Trend")).tag(ChartKind.trend)
                    Text(L("Гістограма", "Histogram")).tag(ChartKind.histogram)
                    Text(L("Аллан", "Allan")).tag(ChartKind.allan)
                }
                .pickerStyle(.segmented)
                .frame(width: 280)
                .labelsHidden()
                Spacer()
                if kind == .trend {
                    Picker("", selection: $window) {
                        Text("30 c").tag(30.0)
                        Text(L("2 хв", "2 min")).tag(120.0)
                        Text(L("10 хв", "10 min")).tag(600.0)
                        Text(L("усе", "all")).tag(0.0)
                    }
                    .pickerStyle(.segmented)
                    .frame(width: 240)
                    .labelsHidden()
                }
            }
            Group {
                switch kind {
                case .trend: TrendChart(samples: samples)
                case .histogram: HistogramChart(samples: samples)
                case .allan: AllanChart(samples: samples)
                }
            }
            .frame(minHeight: 260)
        }
    }

    var visible: [MeterSample] {
        let all = model.samples
        guard window > 0, let last = all.last else { return all }
        let from = last.t - window * 1000
        let start = all.firstIndex { $0.t >= from } ?? all.count
        return Array(all[start...])
    }
}

struct TrendChart: View {
    var samples: [MeterSample]

    var body: some View {
        let base = samples.last?.base ?? ""
        let points = decimate(samples.filter { $0.base == base }, to: 1200)
        Chart(points, id: \.t) { s in
            LineMark(x: .value("t", Date(timeIntervalSince1970: s.t / 1000)), y: .value("v", s.v))
                .interpolationMethod(.linear)
                .foregroundStyle(Theme.amber)
        }
        .chartYAxis {
            AxisMarks(position: .leading) { v in
                AxisGridLine()
                AxisValueLabel { if let d = v.as(Double.self) { Text(Units.si(d, base, digits: 4)) } }
            }
        }
        .chartYScale(domain: domain(points))
        .overlay {
            if points.isEmpty {
                Text(L("Немає показань", "No readings yet")).foregroundStyle(.secondary)
            }
        }
    }

    /// The value range with a margin; a steady value still gets a readable axis.
    func domain(_ p: [MeterSample]) -> ClosedRange<Double> {
        guard let lo = p.map(\.v).min(), let hi = p.map(\.v).max() else { return 0...1 }
        let pad = max((hi - lo) * 0.08, abs(hi) * 0.002, 1e-12)
        return (lo - pad)...(hi + pad)
    }

    /// Min/max per bucket so spikes survive when thousands of points are shown.
    func decimate(_ s: [MeterSample], to n: Int) -> [MeterSample] {
        guard s.count > n * 2 else { return s }
        let step = Double(s.count) / Double(n)
        var out: [MeterSample] = []
        out.reserveCapacity(n * 2)
        var i = 0.0
        while Int(i) < s.count {
            let chunk = s[Int(i)..<min(s.count, Int(i + step))]
            if let lo = chunk.min(by: { $0.v < $1.v }), let hi = chunk.max(by: { $0.v < $1.v }) {
                out.append(contentsOf: lo.t < hi.t ? [lo, hi] : [hi, lo])
            }
            i += step
        }
        return out
    }
}
