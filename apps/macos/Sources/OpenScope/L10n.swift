// Ukrainian / English. Strings live next to the views that use them:
// `L("Мультиметр", "Multimeter")`; the analysis keys (MeterDisplay, alarms)
// are translated here.
import Foundation

import Observation

/// The app language. Views read it through `L()`, so SwiftUI re-renders the
/// texts that depend on it without rebuilding the window.
@MainActor
@Observable
final class Localization {
    static let shared = Localization()

    var code: String {
        didSet { UserDefaults.standard.set(code, forKey: "lang") }
    }

    private init() {
        let saved = UserDefaults.standard.string(forKey: "lang")
        let known = AppStrings.languages.map(\.code)
        if let saved, known.contains(saved) {
            code = saved
        } else {
            // first start: the system language when we have it, else Ukrainian
            let system = Locale.preferredLanguages.first.map { String($0.prefix(2)) } ?? "uk"
            code = known.contains(system) ? system : "uk"
        }
    }
}

/// `L(uk, en)` with two literals: Ukrainian and English come from the call,
/// the other languages from i18n/app.csv (tools/i18n_gen.py); a missing
/// translation falls back to English.
@MainActor
func L(_ uk: String, _ en: String) -> String {
    switch Localization.shared.code {
    case "uk": return uk
    case "en": return en
    case let code: return AppStrings.table[en]?[code] ?? en
    }
}

@MainActor
enum Keys {
    static func text(_ key: String) -> String {
        let t: [String: (String, String)] = [
            "db": ("дБ", "dB"),
            "d_short": ("коротке замикання", "short"),
            "d_schottky": ("Шотткі / германій", "Schottky / germanium"),
            "d_si": ("кремнієвий діод", "silicon diode"),
            "d_double": ("два переходи", "two junctions"),
            "d_led": ("світлодіод", "LED"),
            "d_high": ("високий спад / обрив", "high drop / open"),
            "d_open": ("розрив — діод не підключено", "open — no diode"),
            "live_yes": ("ФАЗА! Небезпечна напруга", "LIVE! Dangerous voltage"),
            "live_no": ("фази немає", "no live wire"),
            "overload": ("перевантаження", "overload"),
            "beyondRange": ("поза діапазоном", "beyond the range"),
            "notDmm": ("Прилад не на екрані мультиметра — натисніть, щоб перейти", "The meter is not on its multimeter screen — click to switch"),
            "hvDanger": ("НЕБЕЗПЕЧНА НАПРУГА", "DANGEROUS VOLTAGE"),
            "hvWarn": ("Висока напруга ≥ 30 В", "High voltage ≥ 30 V"),
        ]
        guard let v = t[key] else { return key }
        return L(v.0, v.1)
    }
}
