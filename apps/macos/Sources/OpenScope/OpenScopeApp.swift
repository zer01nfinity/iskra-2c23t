// OpenScope for macOS: a main window with the instruments and a menu-bar
// item with the reading and quick controls (it stays when the window closes).
import AppKit
import OpenScopeCore
import SwiftUI

final class AppDelegate: NSObject, NSApplicationDelegate {
    private var statusItem: StatusItemController?

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { false }

    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool {
        if !flag { MainActor.assumeIsolated { statusItem?.openMain() } }
        return true
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        MainActor.assumeIsolated {
            statusItem = StatusItemController(model: AppModel.shared)
        }
        // Visual check: --snapshot=<png> [--section=scope] [--demo] renders the
        // main window after a few seconds and quits.
        guard let path = argValue("snapshot") else { return }
        let delay = Double(argValue("delay") ?? "") ?? 5
        DispatchQueue.main.asyncAfter(deadline: .now() + delay) {
            guard let window = NSApp.windows.first(where: { $0.isVisible && $0.contentView != nil && $0.frame.width > 600 }),
                  let view = window.contentView,
                  let rep = view.bitmapImageRepForCachingDisplay(in: view.bounds) else {
                NSApp.terminate(nil)
                return
            }
            view.cacheDisplay(in: view.bounds, to: rep)
            try? rep.representation(using: .png, properties: [:])?.write(to: URL(fileURLWithPath: path))
            NSApp.terminate(nil)
        }
    }
}

func argValue(_ name: String) -> String? {
    CommandLine.arguments.first { $0.hasPrefix("--\(name)=") }.map { String($0.dropFirst(name.count + 3)) }
}

@main
struct OpenScopeApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate
    @State private var model = AppModel.shared

    var body: some Scene {
        Window("OpenScope", id: "main") {
            ContentView()
                .environment(model)
                .frame(minWidth: 1020, minHeight: 680)
        }
        .defaultSize(width: 1260, height: 840)
        .commands {
            CommandGroup(after: .sidebar) {
                ForEach(Array(Section.allCases.enumerated()), id: \.element) { i, s in
                    Button(s.title) { model.section = s }
                        .keyboardShortcut(KeyEquivalent(Character(String(i + 1))), modifiers: .command)
                }
            }
        }
    }
}

struct ContentView: View {
    @Environment(AppModel.self) private var model
    @Environment(\.openWindow) private var openWindow

    var body: some View {
        @Bindable var model = model
        NavigationSplitView {
            List(Section.allCases, selection: $model.section) { s in
                Label(s.title, systemImage: s.icon)
                    .tag(s)
            }
            .navigationSplitViewColumnWidth(min: 170, ideal: 190, max: 240)
            .safeAreaInset(edge: .bottom) { SidebarFooter() }
        } detail: {
            Group {
                if CommandLine.arguments.contains("--menubar-preview") {
                    MenuBarPanel().background(.background, in: RoundedRectangle(cornerRadius: 10)).padding(30)
                } else {
                switch model.section {
                case .dmm: MultimeterView()
                case .scope: ScopeView()
                case .gen: GeneratorView()
                case .panel: FrontPanelView()
                case .tests: TestsView()
                case .system: SystemView()
                }
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
            .navigationTitle(model.section.title)
            .toolbar {
                ToolbarItemGroup(placement: .primaryAction) {
                    ConnectionBadge(state: model.connectionState, text: model.connectionText)
                    LanguageMenu()
                }
            }
            .overlay(alignment: .bottom) {
                if let m = model.message {
                    Text(m.text)
                        .font(.callout)
                        .padding(.horizontal, 14)
                        .padding(.vertical, 8)
                        .background(m.error ? Theme.red.opacity(0.9) : Color.secondary.opacity(0.25), in: Capsule())
                        .foregroundStyle(m.error ? .white : .primary)
                        .padding(.bottom, 16)
                        .transition(.move(edge: .bottom).combined(with: .opacity))
                }
            }
            .animation(.spring(duration: 0.3), value: model.message?.text)
        }
        .tint(model.section.accent)
        .onAppear { model.openMainWindow = { [openWindow] in openWindow(id: "main") } }
    }
}

/// Language choice: every language of i18n/languages.csv, by its own name.
struct LanguageMenu: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        @Bindable var model = model
        Picker(selection: $model.lang) {
            ForEach(AppStrings.languages, id: \.code) { l in
                Text(l.name).tag(l.code)
            }
        } label: {
            Image(systemName: "globe")
        }
        .pickerStyle(.menu)
        .fixedSize()
        .help(L("Мова", "Language"))
    }
}

/// Device line at the bottom of the sidebar: model, firmware, battery.
struct SidebarFooter: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        @Bindable var model = model
        VStack(alignment: .leading, spacing: 6) {
            Divider()
            if let idn = model.session.idn {
                Text("\(idn.model) \(idn.hw)").font(.caption.weight(.semibold))
                Text(idn.version).font(.caption2).foregroundStyle(.secondary).lineLimit(1)
            } else {
                Text(L("Шукаю прилад…", "Looking for the meter…")).font(.caption).foregroundStyle(.secondary)
            }
            if let sys = model.session.system, model.session.connected {
                Label("\(sys.batteryPct)%\(sys.charging ? " ⚡" : "")", systemImage: batteryIcon(sys.batteryPct))
                    .font(.caption)
                    .foregroundStyle(sys.batteryPct <= 15 ? Theme.red : .secondary)
            }
            Toggle(L("Демо-прилад", "Demo meter"), isOn: $model.demo)
                .toggleStyle(.switch)
                .controlSize(.mini)
                .font(.caption)
        }
        .padding(.horizontal, 14)
        .padding(.bottom, 10)
    }

    func batteryIcon(_ pct: Int) -> String {
        pct > 87 ? "battery.100" : pct > 62 ? "battery.75" : pct > 37 ? "battery.50" : pct > 12 ? "battery.25" : "battery.0"
    }
}
