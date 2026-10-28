// Test scripts: a short script runs against the meter and checks readings
// (incoming inspection of a board: supply rails, resistors, signal path).
import OpenScopeCore
import SwiftUI

/// Readings for the script runner, fed by the session on the main actor.
final class ReadingFeed: @unchecked Sendable {
    private let lock = NSLock()
    private var waiters: [CheckedContinuation<ScriptReading?, Never>] = []

    func push(_ r: ScriptReading) {
        lock.lock()
        let w = waiters
        waiters.removeAll()
        lock.unlock()
        w.forEach { $0.resume(returning: r) }
    }

    func next(timeoutMs: Double) async -> ScriptReading? {
        await withTaskGroup(of: ScriptReading?.self) { group in
            group.addTask {
                await withCheckedContinuation { c in
                    self.lock.lock()
                    self.waiters.append(c)
                    self.lock.unlock()
                }
            }
            group.addTask {
                try? await Task.sleep(for: .milliseconds(max(1, timeoutMs)))
                return nil
            }
            let first = await group.next() ?? nil
            if first == nil { self.flush() }
            group.cancelAll()
            return first
        }
    }

    private func flush() {
        lock.lock()
        let w = waiters
        waiters.removeAll()
        lock.unlock()
        w.forEach { $0.resume(returning: nil) }
    }
}

struct TestsView: View {
    @Environment(AppModel.self) private var model
    @AppStorage("testScript") private var script = TestsView.example
    @State private var results: [ScriptStepResult] = []
    @State private var summary: ScriptRun?
    @State private var running: Task<Void, Never>?
    @State private var feed = ReadingFeed()

    static let example = """
    # Приклад: шина 5 В і підтяжка 10 кОм
    note "плата на перевірці"
    mode DCV
    wait 1s
    expect 4.9..5.1 V within 3s

    mode RES
    expect 10k ±5% Ω within 4s

    # сигнальний тракт: генератор на CH1
    gen wave SINE
    gen freq 1k
    gen amp 1.0
    gen out on
    wait 300ms
    gen out off
    """

    var body: some View {
        let parsed = TestScript.parse(script)
        HStack(alignment: .top, spacing: 14) {
            VStack(spacing: 14) {
                Panel(L("Сценарій", "Script"), trailing: AnyView(
                    HStack {
                        if running != nil {
                            Button(L("Зупинити", "Stop")) { running?.cancel() }
                        } else {
                            Button(L("Запустити", "Run")) { run(parsed.steps) }
                                .buttonStyle(.borderedProminent)
                                .disabled(!model.session.connected || !parsed.errors.isEmpty)
                                .keyboardShortcut("r", modifiers: [.command, .shift])
                        }
                    }
                )) {
                    TextEditor(text: $script)
                        .font(.system(size: 13, design: .monospaced))
                        .frame(minHeight: 260)
                        .scrollContentBackground(.hidden)
                        .padding(6)
                        .background(Color.primary.opacity(0.04), in: RoundedRectangle(cornerRadius: 8))
                    ForEach(parsed.errors, id: \.line) { e in
                        Text(L("Рядок ", "Line ") + "\(e.line): \(e.msg)").font(.caption).foregroundStyle(Theme.red)
                    }
                }
                Panel(L("Результати", "Results"), trailing: AnyView(
                    HStack {
                        if let s = summary {
                            Text("✓ \(s.passed)   ✗ \(s.failed)").font(Theme.digits(13))
                                .foregroundStyle(s.failed == 0 ? Theme.green : Theme.red)
                        }
                        Button(L("Звіт CSV", "CSV report")) {
                            let csv = TestScript.reportCsv(results, meta: [("device", model.session.idn?.version ?? ""),
                                                                           ("date", ISO8601DateFormatter().string(from: Date()))])
                            model.save(Data(csv.utf8), name: "test-report.csv", types: ["csv"])
                        }
                        .disabled(results.isEmpty)
                    }
                )) {
                    Table(results) {
                        TableColumn("#") { r in Text("\(r.line)").monospacedDigit() }.width(36)
                        TableColumn(L("Крок", "Step")) { r in Text(r.src).font(.system(.body, design: .monospaced)) }
                        TableColumn(L("Стан", "Status")) { r in
                            Text(r.status.rawValue.uppercased()).bold().foregroundStyle(color(r.status))
                        }
                        .width(70)
                        TableColumn(L("Деталі", "Detail")) { r in Text(r.detail) }
                    }
                    .frame(minHeight: 220)
                }
            }
            Panel(L("Синтаксис", "Syntax")) {
                Text("""
                mode DCV | ACV | RES | …
                screen DMM | SCOPE | GEN
                wait 500ms | 2s
                expect 4.9..5.1 V
                expect 10k ±1% Ω within 3s
                expect OPEN
                gen wave SINE | freq 1k
                gen amp 2.5 | duty 50 | out on
                key F1 [long]
                send <command>
                note "text"
                # comment
                """)
                .font(.system(size: 12, design: .monospaced))
                .textSelection(.enabled)
            }
            .frame(width: 280)
        }
        .padding(16)
        .onAppear {
            model.readingObservers = [{ [feed] r, _ in feed.push(ScriptReading(r)) }]
        }
    }

    func color(_ s: ScriptStepResult.Status) -> Color {
        switch s {
        case .pass: return Theme.green
        case .fail, .error: return Theme.red
        case .skipped: return .secondary
        case .done: return .primary
        }
    }

    func run(_ steps: [ScriptStep]) {
        results = []
        summary = nil
        let ctx = ScriptContext(runner: model.session.runner, nextReading: { [feed] ms in await feed.next(timeoutMs: ms) })
        running = Task {
            let run = await TestScript.run(steps, context: ctx) { r in
                Task { @MainActor in results.append(r) }
            }
            summary = run
            results = run.results
            running = nil
        }
    }
}

extension ScriptStepResult: Identifiable {
    public var id: String { "\(line):\(src)" }
}
