// Oscilloscope: live capture (WAVE?), signal / spectrum / Bode / XY & V-I /
// power / bus decoder views, measurements, pass-fail mask, reference
// waveforms and exports (CSV, LTspice PWL, PNG).
import AppKit
import OpenScopeCore
import SwiftUI

enum ScopeMode: String, CaseIterable, Identifiable {
    case signal, spectrum, bode, xy, power, decoder

    var id: String { rawValue }

    @MainActor var title: String {
        switch self {
        case .signal: return L("Сигнал", "Signal")
        case .spectrum: return L("Спектр", "Spectrum")
        case .bode: return "Bode"
        case .xy: return "XY / V-I"
        case .power: return L("Потужність", "Power")
        case .decoder: return L("Декодер", "Decoder")
        }
    }
}

enum BusKind: String, CaseIterable {
    case uart = "UART", i2c = "I²C", spi = "SPI"
}

@MainActor
@Observable
final class ScopeState {
    var mode = ScopeMode.signal
    var capture: WaveCapture?
    var csv: Data?
    var bode: [BodePoint] = []
    var live = false
    var running: Bool?
    var show = [true, true]
    var mask = MaskTester()
    var maskTol = 100.0
    var refs = RefStore()
    var shuntOhm = 100.0
    var probe = 1.0
    var ampsPerVolt = 0.01   // 100 Ω shunt -> 10 mA per volt
    var bus = BusKind.uart
    var uartBaud = 0         // 0 = auto
    var uartInvert = false
    var uartParity = UARTOptions.Parity.none
    var spiMode = 0
    var decoded: [DecodedFrame] = []
    var decodedBaud: Int?
    var lastError: String?

    func analyse() {
        guard let c = capture else { return }
        if mode == .signal, mask.mask != nil {
            _ = mask.check(c.ch1)
        }
        if mode == .decoder {
            switch bus {
            case .uart:
                let d = BusDecoder.decodeUART(samples: c.ch1, sampleNs: c.sampleNs,
                                              options: UARTOptions(baud: uartBaud, invert: uartInvert, parity: uartParity))
                decoded = d.frames
                decodedBaud = d.baud
            case .i2c:
                decoded = BusDecoder.decodeI2C(scl: c.ch1, sda: c.ch2)
                decodedBaud = nil
            case .spi:
                decoded = BusDecoder.decodeSPI(clk: c.ch1, mosi: c.ch2, options: SPIOptions(mode: spiMode)).frames
                decodedBaud = nil
            }
        }
    }
}

struct ScopeView: View {
    @Environment(AppModel.self) private var model
    @State private var st = ScopeState()

    var body: some View {
        HStack(alignment: .top, spacing: 14) {
            VStack(spacing: 10) {
                toolbar
                ScopePlot(st: st)
                    .frame(minHeight: 420)
                if st.mode == .decoder && !st.decoded.isEmpty {
                    Panel(L("Кадри", "Frames")) {
                        Text(BusDecoder.framesText(st.decoded))
                            .font(.system(.callout, design: .monospaced))
                            .textSelection(.enabled)
                            .frame(maxWidth: .infinity, alignment: .leading)
                    }
                }
            }
            ScrollView {
                VStack(spacing: 14) {
                    MeasurementsPanel(st: st)
                    modePanel
                    if st.mode == .signal {
                        MaskPanel(st: st)
                        RefsPanel(st: st)
                    }
                    ExportPanel(st: st)
                }
            }
            .frame(width: 330)
        }
        .padding(16)
        .task(id: st.live && model.session.connected) { await liveLoop() }
        .task(id: model.session.screen) { await refreshRun() }
        .task(id: model.session.connected) { syncDemoSignal() }
        .onChange(of: st.mode) { _, m in
            if m == .bode { Task { await loadBode() } }
            syncDemoSignal()
            st.analyse()
        }
        .onChange(of: st.bus) { _, _ in
            syncDemoSignal()
            st.analyse()
        }
        .onAppear {
            // snapshots: --live, --scope=xy|power|decoder|spectrum|bode
            if CommandLine.arguments.contains("--live") { st.live = true }
            if let m = argValue("scope").flatMap(ScopeMode.init(rawValue:)) { st.mode = m }
        }
    }

    private var toolbar: some View {
        Panel {
            HStack(spacing: 10) {
                Picker("", selection: $st.mode) {
                    ForEach(ScopeMode.allCases) { Text($0.title).tag($0) }
                }
                .pickerStyle(.segmented)
                .labelsHidden()
            }
            HStack(spacing: 10) {
                Toggle("CH1", isOn: $st.show[0]).toggleStyle(.checkbox).foregroundStyle(Theme.ch1)
                Toggle("CH2", isOn: $st.show[1]).toggleStyle(.checkbox).foregroundStyle(Theme.ch2)
                if let c = st.capture {
                    Text("\(c.ch1.count) × \(Units.si(c.sampleNs * 1e-9, "s"))")
                        .font(.caption.monospacedDigit()).foregroundStyle(.secondary)
                }
                Spacer()
                Button(st.running == false ? "▶ RUN" : "■ STOP") {
                    Task {
                        await model.run(Cmd.scopeRun(st.running == false))
                        await refreshRun()
                    }
                }
                .disabled(model.session.screen != "SCOPE")
                Toggle(L("Наживо", "Live"), isOn: $st.live).toggleStyle(.button).tint(Theme.green)
                Button(L("Захопити", "Capture")) { Task { await captureOnce() } }
                    .keyboardShortcut("r", modifiers: .command)
            }
        }
        .disabled(!model.session.connected)
    }

    @ViewBuilder
    private var modePanel: some View {
        switch st.mode {
        case .xy: VIPanel(st: st)
        case .power: PowerPanel(st: st)
        case .decoder: DecoderPanel(st: st)
        case .bode:
            Panel("Bode") {
                Button(L("Оновити з приладу", "Reload from the meter")) { Task { await loadBode() } }
                if let f3 = bodeCorner(st.bode) {
                    Text(L("−3 дБ ≈ ", "−3 dB ≈ ") + formatHz(f3)).font(Theme.digits(15))
                }
                Text(L("Розгортку запускають на приладі: CH1 довго → ГРАФІК BODE.",
                       "Start the sweep on the meter: hold CH1 → BODE PLOT."))
                    .font(.caption).foregroundStyle(.secondary)
            }
        default: EmptyView()
        }
    }

    /// The demo meter feeds whatever the selected view needs.
    private func syncDemoSignal() {
        guard model.session.demo, model.session.connected else { return }
        let signal: String
        switch st.mode {
        case .xy: signal = "VI"
        case .power: signal = "POWER"
        case .decoder: signal = st.bus == .uart ? "UART" : st.bus == .i2c ? "I2C" : "SPI"
        default: signal = "WAVE"
        }
        Task { await model.run("DEMO:SIGNAL \(signal)") }
    }

    private func refreshRun() async {
        guard model.session.connected, model.session.screen == "SCOPE" else {
            st.running = nil
            return
        }
        st.running = (try? await model.session.send(Cmd.scopeRunQuery)) == "1"
    }

    private func ensureScopeScreen() async {
        if model.session.screen != "SCOPE" { await model.run(Cmd.setScreen("SCOPE")) }
    }

    private func captureOnce() async {
        await ensureScopeScreen()
        do {
            let w = try await model.session.wave()
            st.capture = w.capture
            st.csv = w.csv
            st.analyse()
        } catch {
            model.flash(error.localizedDescription, error: true)
        }
    }

    private func liveLoop() async {
        guard st.live, model.session.connected else { return }
        await ensureScopeScreen()
        var misses = 0
        while !Task.isCancelled, st.live, model.session.connected {
            do {
                let w = try await model.session.wave()
                st.capture = w.capture
                st.csv = w.csv
                st.analyse()
                misses = 0
            } catch {
                misses += 1   // no frame yet after a settings change
                if misses > 12 {
                    st.live = false
                    model.flash(error.localizedDescription, error: true)
                }
            }
            try? await Task.sleep(for: .milliseconds(150))
        }
    }

    private func loadBode() async {
        do {
            st.bode = try await model.session.bode().points
        } catch {
            model.flash(error.localizedDescription, error: true)
        }
    }

    private func bodeCorner(_ p: [BodePoint]) -> Double? {
        guard let first = p.first else { return nil }
        return p.first { $0.db <= first.db - 3 }?.hz
    }
}

// MARK: - plot

struct ScopePlot: View {
    var st: ScopeState

    var body: some View {
        Canvas { ctx, size in
            let rect = CGRect(origin: .zero, size: size).insetBy(dx: 4, dy: 4)
            drawGrid(ctx, rect)
            switch st.mode {
            case .signal, .decoder: drawSignal(ctx, rect)
            case .spectrum: drawSpectrum(ctx, rect)
            case .bode: drawBode(ctx, rect)
            case .xy: drawXY(ctx, rect)
            case .power: drawPower(ctx, rect)
            }
        }
        .background(Color.black.opacity(0.85), in: RoundedRectangle(cornerRadius: 8))
        .overlay {
            if st.capture == nil && st.mode != .bode {
                Text(L("Натисніть «Наживо» або «Захопити»", "Press Live or Capture")).foregroundStyle(.secondary)
            }
        }
    }

    func drawGrid(_ ctx: GraphicsContext, _ r: CGRect) {
        var grid = Path()
        for i in 0...12 {
            let x = r.minX + r.width * CGFloat(i) / 12
            grid.move(to: CGPoint(x: x, y: r.minY))
            grid.addLine(to: CGPoint(x: x, y: r.maxY))
        }
        for i in 0...8 {
            let y = r.minY + r.height * CGFloat(i) / 8
            grid.move(to: CGPoint(x: r.minX, y: y))
            grid.addLine(to: CGPoint(x: r.maxX, y: y))
        }
        ctx.stroke(grid, with: .color(.white.opacity(0.08)), lineWidth: 1)
        var axes = Path()
        axes.move(to: CGPoint(x: r.midX, y: r.minY))
        axes.addLine(to: CGPoint(x: r.midX, y: r.maxY))
        axes.move(to: CGPoint(x: r.minX, y: r.midY))
        axes.addLine(to: CGPoint(x: r.maxX, y: r.midY))
        ctx.stroke(axes, with: .color(.white.opacity(0.18)), lineWidth: 1)
    }

    /// Polyline with min/max per pixel column, so a 2048-point capture stays crisp.
    func trace(_ v: [Double], _ r: CGRect, range: Double, offset: Double = 0) -> Path {
        var p = Path()
        guard v.count > 1, range > 0 else { return p }
        let cols = max(1, Int(r.width))
        let per = Double(v.count) / Double(cols)
        func y(_ mv: Double) -> CGFloat { r.midY - CGFloat((mv - offset) / range) * r.height / 2 }
        for c in 0..<cols {
            let a = Int(Double(c) * per)
            let b = min(v.count, max(a + 1, Int(Double(c + 1) * per)))
            let chunk = v[a..<b]
            let x = r.minX + CGFloat(c)
            let lo = chunk.min() ?? 0, hi = chunk.max() ?? 0
            if c == 0 { p.move(to: CGPoint(x: x, y: y(chunk.first ?? 0))) }
            p.addLine(to: CGPoint(x: x, y: y(hi)))
            p.addLine(to: CGPoint(x: x, y: y(lo)))
        }
        return p
    }

    func range(_ c: WaveCapture) -> Double {
        let m = max(c.ch1.map(abs).max() ?? 0, c.ch2.map(abs).max() ?? 0)
        let div = max(c.vdivMv[0], c.vdivMv[1])
        return max(div > 0 ? div * 4 : 0, m * 1.1, 1)
    }

    func drawSignal(_ ctx: GraphicsContext, _ r: CGRect) {
        guard let c = st.capture else { return }
        let rng = range(c)
        if st.refs.visible {
            for (slot, ref) in st.refs.slots {
                let color = slot == .A ? Color.white.opacity(0.35) : Color.purple.opacity(0.45)
                ctx.stroke(trace(ref.ch1, r, range: rng), with: .color(color), style: StrokeStyle(lineWidth: 1, dash: [4, 3]))
            }
        }
        if let m = st.mask.mask {
            ctx.stroke(trace(m.hi, r, range: rng), with: .color(Theme.green.opacity(0.5)), lineWidth: 1)
            ctx.stroke(trace(m.lo, r, range: rng), with: .color(Theme.green.opacity(0.5)), lineWidth: 1)
            if let first = st.mask.last?.first {
                let x = r.minX + r.width * CGFloat(first) / CGFloat(max(1, c.ch1.count))
                var p = Path()
                p.move(to: CGPoint(x: x, y: r.minY))
                p.addLine(to: CGPoint(x: x, y: r.maxY))
                ctx.stroke(p, with: .color(Theme.red), lineWidth: 2)
            }
        }
        if st.show[1] { ctx.stroke(trace(c.ch2, r, range: rng), with: .color(Theme.ch2), lineWidth: 1.4) }
        if st.show[0] { ctx.stroke(trace(c.ch1, r, range: rng), with: .color(Theme.ch1), lineWidth: 1.4) }
        if st.mode == .decoder {
            for f in st.decoded {
                let x0 = r.minX + r.width * CGFloat(f.start) / CGFloat(max(1, c.ch1.count))
                let x1 = r.minX + r.width * CGFloat(f.end) / CGFloat(max(1, c.ch1.count))
                let box = CGRect(x: x0, y: r.minY + 6, width: max(14, x1 - x0), height: 18)
                ctx.fill(Path(roundedRect: box, cornerRadius: 3), with: .color(f.error == nil ? Theme.green.opacity(0.25) : Theme.red.opacity(0.35)))
                ctx.draw(Text(f.label).font(.system(size: 10, design: .monospaced)).foregroundColor(.white),
                         at: CGPoint(x: box.midX, y: box.midY))
            }
        }
        label(ctx, r, "\(Units.si(rng / 4 / 1000, "V"))/div", Theme.ch1)
    }

    func label(_ ctx: GraphicsContext, _ r: CGRect, _ text: String, _ c: Color) {
        ctx.draw(Text(text).font(.system(size: 11, design: .monospaced)).foregroundColor(c),
                 at: CGPoint(x: r.minX + 8, y: r.maxY - 10), anchor: .leading)
    }

    func drawSpectrum(_ ctx: GraphicsContext, _ r: CGRect) {
        guard let c = st.capture else { return }
        for (k, ch) in [c.ch1, c.ch2].enumerated() where st.show[k] {
            guard let s = Spectrum(samplesMv: ch, sampleNs: c.sampleNs), s.db.count > 1 else { continue }
            let top = 20.0, bottom = -100.0
            var p = Path()
            for (i, db) in s.db.enumerated() {
                let x = r.minX + r.width * CGFloat(i) / CGFloat(s.db.count - 1)
                let y = r.minY + r.height * CGFloat((top - max(bottom, min(top, db))) / (top - bottom))
                i == 0 ? p.move(to: CGPoint(x: x, y: y)) : p.addLine(to: CGPoint(x: x, y: y))
            }
            ctx.stroke(p, with: .color(k == 0 ? Theme.ch1 : Theme.ch2), lineWidth: 1.2)
            if k == 0 || !st.show[0] {
                label(ctx, r, "PK \(formatHz(s.peak.hz)) \(String(format: "%.1f", s.peak.db)) dBV · 0…\(formatHz(s.binHz * Double(s.db.count)))", .white)
            }
        }
    }

    func drawBode(_ ctx: GraphicsContext, _ r: CGRect) {
        let pts = st.bode
        guard pts.count > 1, let f0 = pts.first?.hz, let f1 = pts.last?.hz, f1 > f0 else {
            ctx.draw(Text(L("Немає результатів Bode", "No Bode results")).foregroundColor(.secondary), at: CGPoint(x: r.midX, y: r.midY))
            return
        }
        let lx = { (f: Double) in r.minX + r.width * CGFloat(log10(f / f0) / log10(f1 / f0)) }
        var mag = Path(), ph = Path()
        for (i, p) in pts.enumerated() {
            let x = lx(p.hz)
            let ym = r.minY + r.height / 2 * CGFloat((20 - max(-60, min(20, p.db))) / 80)
            let yp = r.midY + r.height / 2 * CGFloat((180 - max(-180, min(180, p.deg))) / 360)
            i == 0 ? mag.move(to: CGPoint(x: x, y: ym)) : mag.addLine(to: CGPoint(x: x, y: ym))
            i == 0 ? ph.move(to: CGPoint(x: x, y: yp)) : ph.addLine(to: CGPoint(x: x, y: yp))
        }
        ctx.stroke(mag, with: .color(Theme.cyan), lineWidth: 1.6)
        ctx.stroke(ph, with: .color(Theme.amber), lineWidth: 1.6)
        label(ctx, r, "\(formatHz(f0)) … \(formatHz(f1))   " + L("дБ (+20…−60) · фаза (±180°)", "dB (+20…−60) · phase (±180°)"), .white)
    }

    func drawXY(_ ctx: GraphicsContext, _ r: CGRect) {
        guard let c = st.capture else { return }
        let xy = XYPairs(ch1Mv: c.ch1, ch2Mv: c.ch2, shuntOhm: st.shuntOhm)
        let xr = VICurve.niceRange(xy.x), yr = VICurve.niceRange(xy.y)
        guard xr > 0, yr > 0 else { return }
        var p = Path()
        for i in 0..<min(xy.x.count, xy.y.count) {
            let pt = CGPoint(x: r.midX + CGFloat(xy.x[i] / xr) * r.width / 2, y: r.midY - CGFloat(xy.y[i] / yr) * r.height / 2)
            p.addEllipse(in: CGRect(x: pt.x - 1, y: pt.y - 1, width: 2, height: 2))
        }
        ctx.fill(p, with: .color(Theme.green))
        label(ctx, r, "X ±\(Units.si(xr, "V"))   Y ±\(Units.si(yr, "A"))", .white)
    }

    func drawPower(_ ctx: GraphicsContext, _ r: CGRect) {
        guard let c = st.capture,
              let pa = PowerAnalysis(ch1Mv: c.ch1, ch2Mv: c.ch2, sampleNs: c.sampleNs, probe: st.probe, ampsPerVolt: st.ampsPerVolt)
        else { return }
        let rng = max(pa.p.map(abs).max() ?? 0, 1e-9) * 1.1
        ctx.stroke(trace(pa.p, r, range: rng), with: .color(Theme.orange), lineWidth: 1.4)
        label(ctx, r, "P ±\(Units.si(rng, "W"))", Theme.orange)
    }
}

// MARK: - side panels

struct MeasurementsPanel: View {
    var st: ScopeState

    var body: some View {
        let c = st.capture
        let m = [c.flatMap { WaveMeasurements(samples: $0.ch1, sampleNs: $0.sampleNs) },
                 c.flatMap { WaveMeasurements(samples: $0.ch2, sampleNs: $0.sampleNs) }]
        Panel(L("Вимірювання", "Measurements"), accent: Theme.cyan) {
            Grid(alignment: .trailing, horizontalSpacing: 12, verticalSpacing: 5) {
                GridRow {
                    Text("").gridColumnAlignment(.leading)
                    Text("CH1").foregroundStyle(Theme.ch1).bold()
                    Text("CH2").foregroundStyle(Theme.ch2).bold()
                }
                row("Vpp", m.map { $0.map { Units.si($0.vpp / 1000, "V") } })
                row("Vrms", m.map { $0.map { Units.si($0.rms / 1000, "V") } })
                row(L("Середнє", "Mean"), m.map { $0.map { Units.si($0.mean / 1000, "V") } })
                row(L("Мін", "Min"), m.map { $0.map { Units.si($0.min / 1000, "V") } })
                row(L("Макс", "Max"), m.map { $0.map { Units.si($0.max / 1000, "V") } })
                row(L("Частота", "Freq"), m.map { $0?.freqHz.map(formatHz) })
                row(L("Заповн.", "Duty"), m.map { $0?.duty.map { String(format: "%.1f %%", $0) } })
            }
            .font(.system(size: 12, design: .monospaced))
        }
    }

    func row(_ label: String, _ v: [String?]) -> some View {
        GridRow {
            Text(label).foregroundStyle(.secondary).gridColumnAlignment(.leading)
            Text(v[0] ?? "—")
            Text(v[1] ?? "—")
        }
    }
}

struct VIPanel: View {
    @Bindable var st: ScopeState
    @Environment(AppModel.self) private var model

    var body: some View {
        let c = st.capture
        let xy = c.map { XYPairs(ch1Mv: $0.ch1, ch2Mv: $0.ch2, shuntOhm: st.shuntOhm) }
        let sum = xy.flatMap { VISummary(v: $0.x, i: $0.y) }
        Panel(L("Характериограф V-I", "V-I curve tracer"), accent: Theme.green) {
            HStack {
                Text(L("Шунт, Ω", "Shunt, Ω")).foregroundStyle(.secondary)
                TextField("100", value: $st.shuntOhm, format: .number).textFieldStyle(.roundedBorder).frame(width: 80)
            }
            Button(L("Запустити (синус 50 Гц)", "Start (50 Hz sine)")) {
                Task {
                    for cmd in [Cmd.genWave("SINE"), Cmd.genFreq(50), Cmd.genAmp(3.3), Cmd.genOut(true)] { await model.run(cmd) }
                    st.live = true
                }
            }
            if let sum {
                Text("\(L("Тип", "Kind")): \(VIKind(sum).rawValue)").font(.callout.bold())
                Text("R ≈ \(Units.si(sum.ohms, "Ω"))  r² \(String(format: "%.3f", sum.r2))").font(Theme.digits(13))
                if let k = sum.kneeFwd { Text(L("Пряме коліно ", "Forward knee ") + Units.si(k, "V")).font(Theme.digits(13)) }
                if let k = sum.kneeRev { Text(L("Зворотне коліно ", "Reverse knee ") + Units.si(k, "V")).font(Theme.digits(13)) }
            }
            Text(L("CH1 — напруга на деталі, CH2 — на шунті до землі. Деталь знеструмлена!",
                   "CH1 across the part, CH2 across the shunt to ground. The part must be unpowered!"))
                .font(.caption).foregroundStyle(.secondary)
        }
    }
}

struct PowerPanel: View {
    @Bindable var st: ScopeState

    var body: some View {
        let c = st.capture
        let pa = c.flatMap { PowerAnalysis(ch1Mv: $0.ch1, ch2Mv: $0.ch2, sampleNs: $0.sampleNs, probe: st.probe, ampsPerVolt: st.ampsPerVolt) }
        Panel(L("Потужність CH1 × CH2", "Power CH1 × CH2"), accent: Theme.orange) {
            HStack {
                Text(L("Щуп CH1", "CH1 probe")).foregroundStyle(.secondary)
                Picker("", selection: $st.probe) { Text("×1").tag(1.0); Text("×10").tag(10.0) }.labelsHidden().frame(width: 80)
            }
            HStack {
                Text(L("CH2, А/В", "CH2, A/V")).foregroundStyle(.secondary)
                TextField("0.01", value: $st.ampsPerVolt, format: .number).textFieldStyle(.roundedBorder).frame(width: 90)
            }
            if let pa {
                Grid(alignment: .leading, verticalSpacing: 4) {
                    GridRow { Text("P сер").foregroundStyle(.secondary); Text(Units.si(pa.pAvg, "W")) }
                    GridRow { Text("P пік").foregroundStyle(.secondary); Text(Units.si(pa.pPeak, "W")) }
                    GridRow { Text("Vrms").foregroundStyle(.secondary); Text(Units.si(pa.vRms, "V")) }
                    GridRow { Text("Irms").foregroundStyle(.secondary); Text(Units.si(pa.iRms, "A")) }
                    GridRow { Text("S").foregroundStyle(.secondary); Text(Units.si(pa.apparent, "VA")) }
                    GridRow { Text("PF").foregroundStyle(.secondary); Text(pa.pf.map { String(format: "%.3f", $0) } ?? "—") }
                    GridRow { Text(L("Енергія", "Energy")).foregroundStyle(.secondary); Text(Units.si(pa.energyJ, "J")) }
                }
                .font(Theme.digits(13))
            }
        }
    }
}

struct DecoderPanel: View {
    @Bindable var st: ScopeState
    @Environment(AppModel.self) private var model

    var body: some View {
        Panel(L("Декодер", "Decoder"), accent: Theme.green) {
            Picker("", selection: $st.bus) {
                ForEach(BusKind.allCases, id: \.self) { Text($0.rawValue).tag($0) }
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            switch st.bus {
            case .uart:
                HStack {
                    Text(L("Швидкість", "Baud")).foregroundStyle(.secondary)
                    TextField(L("авто", "auto"), value: $st.uartBaud, format: .number).textFieldStyle(.roundedBorder).frame(width: 90)
                    if let b = st.decodedBaud, st.uartBaud == 0 { Text("≈ \(b)").font(.caption.monospacedDigit()) }
                }
                Picker(L("Парність", "Parity"), selection: $st.uartParity) {
                    Text("8N1").tag(UARTOptions.Parity.none)
                    Text("8E1").tag(UARTOptions.Parity.even)
                    Text("8O1").tag(UARTOptions.Parity.odd)
                }
                Toggle(L("Інверсія", "Inverted"), isOn: $st.uartInvert)
                Text(L("Дані на CH1.", "Data on CH1.")).font(.caption).foregroundStyle(.secondary)
            case .i2c:
                Text("SCL = CH1, SDA = CH2").font(.caption).foregroundStyle(.secondary)
            case .spi:
                Picker("SPI mode", selection: $st.spiMode) { ForEach(0..<4) { Text("\($0)").tag($0) } }
                Text("CLK = CH1, MOSI = CH2").font(.caption).foregroundStyle(.secondary)
            }
            Button(L("Декодувати", "Decode")) { st.analyse() }
            Text("\(st.decoded.count) " + L("кадрів", "frames")).font(.caption).foregroundStyle(.secondary)
            if model.session.demo {
                Picker(L("Демо-сигнал", "Demo signal"), selection: Binding(get: { model.session.demoDevice.signal },
                                                                         set: { v in Task { await model.run("DEMO:SIGNAL \(v)") } })) {
                    ForEach(DemoFirmware.signals, id: \.self) { Text($0).tag($0) }
                }
            }
        }
        .onChange(of: st.uartBaud) { _, _ in st.analyse() }
        .onChange(of: st.uartParity) { _, _ in st.analyse() }
        .onChange(of: st.uartInvert) { _, _ in st.analyse() }
        .onChange(of: st.spiMode) { _, _ in st.analyse() }
    }
}

struct MaskPanel: View {
    @Bindable var st: ScopeState

    var body: some View {
        Panel(L("Маска «годен / брак»", "Pass / fail mask"), accent: Theme.green) {
            HStack {
                Text(L("Допуск, мВ", "Tolerance, mV")).foregroundStyle(.secondary)
                TextField("100", value: $st.maskTol, format: .number).textFieldStyle(.roundedBorder).frame(width: 80)
            }
            HStack {
                Button(L("Вчити зразок", "Learn")) {
                    if let c = st.capture { st.mask.learn(c.ch1, tolMv: st.maskTol) }
                }
                .disabled(st.capture == nil)
                Button(L("Скинути", "Reset")) { st.mask.reset() }
            }
            if st.mask.mask != nil {
                HStack {
                    Text(st.mask.last?.pass == false ? L("БРАК", "FAIL") : L("ГОДЕН", "PASS"))
                        .font(.headline)
                        .foregroundStyle(st.mask.last?.pass == false ? Theme.red : Theme.green)
                    Spacer()
                    Text("✓ \(st.mask.passed)   ✗ \(st.mask.failed)").font(Theme.digits(13))
                }
            }
        }
    }
}

struct RefsPanel: View {
    @Bindable var st: ScopeState
    @Environment(AppModel.self) private var model

    var body: some View {
        Panel(L("Опорні сигнали", "References")) {
            HStack {
                ForEach(RefSlot.allCases, id: \.self) { slot in
                    Button("→ REF \(slot.rawValue)") {
                        if let c = st.capture { st.refs.save(slot, wave: c) }
                    }
                    .disabled(st.capture == nil)
                }
            }
            HStack {
                Toggle(L("Показувати", "Show"), isOn: $st.refs.visible)
                Button(L("Очистити", "Clear")) { st.refs.clear() }.disabled(!st.refs.any)
            }
            HStack {
                Button(L("Експорт", "Export")) {
                    if let d = try? st.refs.jsonData() { model.save(d, name: "openscope-refs.json", types: ["json"]) }
                }
                .disabled(!st.refs.any)
                Button(L("Імпорт…", "Import…")) {
                    let p = NSOpenPanel()
                    p.allowedContentTypes = [.json]
                    if p.runModal() == .OK, let url = p.url, let d = try? Data(contentsOf: url) {
                        do { _ = try st.refs.load(json: d) } catch { model.flash(error.localizedDescription, error: true) }
                    }
                }
            }
        }
    }
}

struct ExportPanel: View {
    var st: ScopeState
    @Environment(AppModel.self) private var model

    var body: some View {
        Panel(L("Експорт", "Export")) {
            HStack {
                Button("CSV") { if let d = st.csv { model.save(d, name: "capture.csv", types: ["csv"]) } }
                Button("PWL CH1") { pwl(0) }
                Button("PWL CH2") { pwl(1) }
            }
            .disabled(st.capture == nil)
            if !st.bode.isEmpty {
                Button("Bode CSV") {
                    let text = "freq_hz,gain_db,phase_deg\n" + st.bode.map { "\($0.hz),\($0.db),\($0.deg)" }.joined(separator: "\n") + "\n"
                    model.save(Data(text.utf8), name: "bode.csv", types: ["csv"])
                }
            }
            Text(L("PWL — джерело для LTspice / ngspice: V1 in 0 PWL file=capture.pwl",
                   "PWL is a source for LTspice / ngspice: V1 in 0 PWL file=capture.pwl"))
                .font(.caption).foregroundStyle(.secondary)
        }
    }

    func pwl(_ ch: Int) {
        guard let c = st.capture else { return }
        let text = PWL.toPwl(samplesMv: ch == 0 ? c.ch1 : c.ch2, sampleNs: c.sampleNs)
        model.save(Data(text.utf8), name: "capture-ch\(ch + 1).pwl", types: ["pwl", "txt"])
    }
}
