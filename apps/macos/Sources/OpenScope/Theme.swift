// Look of the app: native macOS controls with the meter's own accents
// (amber multimeter, cyan scope, violet generator) and tabular digits.
import SwiftUI

enum Theme {
    static let amber = Color(red: 1.0, green: 0.69, blue: 0.0)
    static let cyan = Color(red: 0.18, green: 0.83, blue: 0.90)
    static let violet = Color(red: 0.70, green: 0.53, blue: 1.0)
    static let orange = Color(red: 1.0, green: 0.48, blue: 0.27)
    static let green = Color(red: 0.24, green: 0.86, blue: 0.52)
    static let red = Color(red: 1.0, green: 0.30, blue: 0.30)
    static let yellow = Color(red: 1.0, green: 0.84, blue: 0.04)
    static let ch1 = Color(red: 0.96, green: 0.77, blue: 0.26)
    static let ch2 = cyan

    static func digits(_ size: CGFloat, weight: Font.Weight = .semibold) -> Font {
        .system(size: size, weight: weight, design: .monospaced).monospacedDigit()
    }

    static let label = Font.system(size: 11, weight: .medium).smallCaps()
}

/// Rounded panel on the window background, with a title in small caps.
struct Panel<Content: View>: View {
    var title: String?
    var accent: Color = .secondary
    var trailing: AnyView?
    @ViewBuilder var content: Content

    init(_ title: String? = nil, accent: Color = .secondary, trailing: AnyView? = nil, @ViewBuilder content: () -> Content) {
        self.title = title
        self.accent = accent
        self.trailing = trailing
        self.content = content()
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            if title != nil || trailing != nil {
                HStack {
                    if let title {
                        Text(title.uppercased())
                            .font(.system(size: 10.5, weight: .semibold))
                            .tracking(1.2)
                            .foregroundStyle(.secondary)
                    }
                    Spacer()
                    trailing
                }
            }
            content
        }
        .padding(14)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(.background.secondary, in: RoundedRectangle(cornerRadius: 12, style: .continuous))
        .overlay(
            RoundedRectangle(cornerRadius: 12, style: .continuous)
                .strokeBorder(Color.primary.opacity(0.06))
        )
    }
}

/// Toggle-like chip used for meter functions and flags.
struct Chip: View {
    var title: String
    var subtitle: String?
    var on: Bool
    var accent: Color = Theme.amber
    var action: () -> Void

    var body: some View {
        Button(action: action) {
            VStack(spacing: 2) {
                Text(title).font(.system(size: 13, weight: .semibold))
                if let subtitle {
                    Text(subtitle).font(.system(size: 9.5)).foregroundStyle(on ? Color.black.opacity(0.65) : .secondary)
                }
            }
            .frame(maxWidth: .infinity, minHeight: subtitle == nil ? 26 : 38)
            .foregroundStyle(on ? Color.black : .primary)
            .background(on ? accent : Color.primary.opacity(0.06), in: RoundedRectangle(cornerRadius: 7, style: .continuous))
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
    }
}

/// Connection pill: green when the meter answers, cyan for the demo meter.
struct ConnectionBadge: View {
    var state: MeterSessionState
    var text: String

    var color: Color {
        switch state {
        case .on: return Theme.green
        case .demo: return Theme.cyan
        case .connecting: return Theme.yellow
        case .off: return .secondary
        }
    }

    var body: some View {
        HStack(spacing: 6) {
            Circle().fill(color).frame(width: 8, height: 8)
                .shadow(color: state == .off ? .clear : color.opacity(0.8), radius: 3)
            Text(text).font(.system(size: 12, weight: .medium))
        }
        .padding(.horizontal, 10)
        .padding(.vertical, 4)
        .background(color.opacity(state == .off ? 0.08 : 0.14), in: Capsule())
    }
}

enum MeterSessionState {
    case off, connecting, on, demo
}
