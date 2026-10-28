// Ukrainian / English. Strings live next to the views that use them:
// `L("Мультиметр", "Multimeter")`; the analysis keys (MeterDisplay, alarms)
// are translated here.
import Foundation

enum Lang: String, CaseIterable {
    case uk, en
}

@MainActor
var currentLang: Lang = Lang(rawValue: UserDefaults.standard.string(forKey: "lang") ?? "uk") ?? .uk

@MainActor
func L(_ uk: String, _ en: String) -> String { currentLang == .uk ? uk : en }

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
        return currentLang == .uk ? v.0 : v.1
    }
}
