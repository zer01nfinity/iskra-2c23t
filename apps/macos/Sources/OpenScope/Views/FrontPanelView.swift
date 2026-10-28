// Virtual front panel: the meter's screen, live, and all its keys (a long
// press over 0.7 s sends the long-press event).
import AppKit
import OpenScopeCore
import SwiftUI

func cgImage(_ img: RGBAImage) -> CGImage? {
    let data = Data(img.pixels) as CFData
    guard let provider = CGDataProvider(data: data) else { return nil }
    return CGImage(width: img.width, height: img.height, bitsPerComponent: 8, bitsPerPixel: 32,
                   bytesPerRow: img.width * 4, space: CGColorSpaceCreateDeviceRGB(),
                   bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue),
                   provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent)
}

struct FrontPanelView: View {
    @Environment(AppModel.self) private var model
    @State private var image: CGImage?
    @State private var fps: Double = 0
    @State private var live = true

    var body: some View {
        HStack(alignment: .top, spacing: 18) {
            VStack(spacing: 12) {
                ZStack {
                    RoundedRectangle(cornerRadius: 14).fill(Color.black)
                    if let image {
                        Image(decorative: image, scale: 1)
                            .interpolation(.none)
                            .resizable()
                            .aspectRatio(4.0 / 3.0, contentMode: .fit)
                            .padding(10)
                    } else {
                        Text(model.session.connected ? L("Завантаження екрана…", "Loading the screen…") : L("Прилад не підключено", "No meter"))
                            .foregroundStyle(.secondary)
                    }
                }
                .frame(width: 660, height: 500)
                Panel {
                    HStack(spacing: 8) {
                        ForEach(["F1", "F2", "F3", "F4"], id: \.self) { KeyButton(name: $0, width: 148) }
                    }
                    HStack {
                        Toggle(L("Наживо", "Live"), isOn: $live).toggleStyle(.switch)
                        Text(String(format: L("%.1f кадр/с", "%.1f fps"), fps)).font(.caption.monospacedDigit()).foregroundStyle(.secondary)
                        Spacer()
                        Button(L("Зберегти PNG", "Save PNG")) { savePNG() }.disabled(image == nil)
                    }
                }
                .frame(width: 660)
            }
            VStack(spacing: 14) {
                Panel(L("Кнопки", "Keys")) {
                    VStack(spacing: 8) {
                        HStack(spacing: 8) {
                            KeyButton(name: "MENU")
                            KeyButton(name: "AUTO")
                            KeyButton(name: "SAVE")
                        }
                        HStack(spacing: 8) {
                            KeyButton(name: "CH1")
                            KeyButton(name: "CH2")
                        }
                        Divider()
                        KeyButton(name: "UP", label: "▲")
                        HStack(spacing: 8) {
                            KeyButton(name: "LEFT", label: "◀")
                            KeyButton(name: "OK")
                            KeyButton(name: "RIGHT", label: "▶")
                        }
                        KeyButton(name: "DOWN", label: "▼")
                    }
                }
                Panel(L("Підказка", "Hint")) {
                    Text(L("Утримання кнопки довше 0.7 с — довге натискання (F1–F4, AUTO, SAVE, CH1). Клавіатура: стрілки, Enter = OK, Esc = MENU, 1–4 = F1–F4, A = AUTO, S = SAVE, C/V = CH1/CH2.",
                           "Hold a key over 0.7 s for a long press (F1–F4, AUTO, SAVE, CH1). Keyboard: arrows, Enter = OK, Esc = MENU, 1–4 = F1–F4, A = AUTO, S = SAVE, C/V = CH1/CH2."))
                        .font(.callout).foregroundStyle(.secondary)
                }
            }
            .frame(width: 300)
        }
        .padding(16)
        .task(id: live && model.session.connected) { await mirror() }
        .focusable()
        .onKeyPress(phases: .down) { press in
            guard let key = keyName(press) else { return .ignored }
            Task { await model.run(Cmd.key(key, long: press.modifiers.contains(.shift) && Cmd.longKeys.contains(key))) }
            return .handled
        }
    }

    func keyName(_ p: KeyPress) -> String? {
        switch p.key {
        case .upArrow: return "UP"
        case .downArrow: return "DOWN"
        case .leftArrow: return "LEFT"
        case .rightArrow: return "RIGHT"
        case .return: return "OK"
        case .escape: return "MENU"
        default:
            switch p.characters.lowercased() {
            case "1": return "F1"
            case "2": return "F2"
            case "3": return "F3"
            case "4": return "F4"
            case "a": return "AUTO"
            case "s": return "SAVE"
            case "c": return "CH1"
            case "v": return "CH2"
            default: return nil
            }
        }
    }

    func mirror() async {
        guard live, model.session.connected else { return }
        var frames = 0
        var since = Date()
        while !Task.isCancelled, live, model.session.connected {
            if let img = try? await model.session.screenshot() {
                image = cgImage(img)
                frames += 1
            }
            let dt = Date().timeIntervalSince(since)
            if dt >= 1 {
                fps = Double(frames) / dt
                frames = 0
                since = Date()
            }
            try? await Task.sleep(for: .milliseconds(model.session.caps.u8 ? 120 : 800))
        }
    }

    func savePNG() {
        guard let image else { return }
        let rep = NSBitmapImageRep(cgImage: image)
        if let png = rep.representation(using: .png, properties: [:]) {
            model.save(png, name: "openscope-screen.png", types: ["png"])
        }
    }
}

/// One meter key: click = short press, hold > 0.7 s = long press.
struct KeyButton: View {
    @Environment(AppModel.self) private var model
    var name: String
    var label: String?
    var width: CGFloat = 80
    @State private var pressed = false
    @State private var downAt: Date?

    var body: some View {
        Text(label ?? name)
            .font(.system(size: 13, weight: .semibold, design: .monospaced))
            .frame(width: width, height: 34)
            .background(pressed ? Theme.amber.opacity(0.6) : Color.primary.opacity(0.08), in: RoundedRectangle(cornerRadius: 8))
            .overlay(RoundedRectangle(cornerRadius: 8).strokeBorder(Color.primary.opacity(0.12)))
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { _ in
                        if downAt == nil {
                            downAt = Date()
                            pressed = true
                        }
                    }
                    .onEnded { _ in
                        let held = downAt.map { Date().timeIntervalSince($0) } ?? 0
                        downAt = nil
                        pressed = false
                        let long = held >= 0.7 && Cmd.longKeys.contains(name)
                        Task { await model.run(Cmd.key(name, long: long)) }
                    }
            )
            .disabled(!model.session.connected)
            .help(Cmd.longKeys.contains(name) ? L("Утримуйте для довгого натискання", "Hold for a long press") : name)
    }
}
