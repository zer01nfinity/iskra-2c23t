// The menu-bar item, made with AppKit rather than SwiftUI's MenuBarExtra:
// MenuBarExtra re-creates its status item whenever the label's view tree
// changes (connected / reading / other screen), and a new item is inserted at
// the far left of the menu bar — under the notch, where macOS hides it. One
// NSStatusItem with a fixed width keeps its place, and `autosaveName` keeps
// the place the user ⌘-dragged it to.
import AppKit
import Observation
import OpenScopeCore
import SwiftUI

@MainActor
final class StatusItemController: NSObject {
    private let item: NSStatusItem
    private let popover = NSPopover()
    private let model: AppModel
    private let font = NSFont.monospacedDigitSystemFont(ofSize: 12, weight: .medium)
    private let wideLength: CGFloat
    private var monitor: Any?

    init(model: AppModel) {
        self.model = model
        // Wide enough for the longest title (at most four significant digits),
        // so the item never changes width while readings come in.
        let sample = NSAttributedString(string: " -8.888 kΩ", attributes: [.font: font])
        wideLength = ceil(sample.size().width) + 24
        item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
        item.autosaveName = "OpenScopeMeter"
        super.init()

        if let button = item.button {
            let image = NSImage(systemSymbolName: "waveform.path.ecg", accessibilityDescription: "waveform.path.ecg")
            image?.isTemplate = true
            button.image = image
            button.imagePosition = .imageLeading
            button.font = font
            button.target = self
            button.action = #selector(toggle(_:))
        }

        let host = NSHostingController(rootView: MenuBarPanel(onOpenMain: { [weak self] in self?.openMain() })
            .environment(model))
        host.sizingOptions = .preferredContentSize
        popover.contentViewController = host
        popover.behavior = .transient
        popover.animates = true

        refresh()
        observe()
    }

    /// Re-runs `refresh` whenever something the title reads changes.
    private func observe() {
        withObservationTracking {
            _ = title()
        } onChange: { [weak self] in
            Task { @MainActor in
                self?.refresh()
                self?.observe()
            }
        }
    }

    private func title() -> String {
        let s = model.session
        _ = Localization.shared.code
        _ = s.reading?.flags.hold
        guard s.connected else { return "" }
        if s.screen == "DMM", let r = s.reading, !r.value.isEmpty {
            let d = describeReading(r)
            return " \(MenuBarLabel.short(d.text)) \(d.unit)"
        }
        return s.screen == "SCOPE" ? " OSC" : (s.screen.isEmpty ? "" : " \(s.screen)")
    }

    private func refresh() {
        let t = title()
        item.length = model.session.connected ? wideLength : NSStatusItem.squareLength
        item.button?.title = t
        item.button?.toolTip = model.session.connected
            ? "OpenScope · \(model.session.idn?.version ?? "")"
            : "OpenScope · " + L("прилад не підключено", "no meter")
        item.button?.appearsDisabled = !model.session.connected
        let held = model.session.reading?.flags.hold == true && model.session.screen == "DMM"
        let symbol = held ? "pause.circle" : "waveform.path.ecg"
        if item.button?.image?.accessibilityDescription != symbol {
            let image = NSImage(systemSymbolName: symbol, accessibilityDescription: symbol)
            image?.isTemplate = true
            item.button?.image = image
        }
    }

    @objc private func toggle(_ sender: Any?) {
        if popover.isShown {
            popover.performClose(sender)
            return
        }
        guard let button = item.button else { return }
        popover.show(relativeTo: button.bounds, of: button, preferredEdge: .minY)
        popover.contentViewController?.view.window?.makeKey()
        // close when the user clicks anywhere else (also in other apps)
        monitor = NSEvent.addGlobalMonitorForEvents(matching: [.leftMouseDown, .rightMouseDown]) { [weak self] _ in
            Task { @MainActor in self?.close() }
        }
    }

    private func close() {
        popover.performClose(nil)
        if let monitor { NSEvent.removeMonitor(monitor) }
        monitor = nil
    }

    func openMain() {
        close()
        NSApp.activate(ignoringOtherApps: true)
        if let w = NSApp.windows.first(where: { $0.identifier?.rawValue.contains("main") == true || $0.title == "OpenScope" }) {
            w.makeKeyAndOrderFront(nil)
        } else {
            model.openMainWindow?()
        }
    }
}
