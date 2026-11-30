// What the app remembers between runs, as JSON in the OS's config folder
// (~/Library/Application Support/OpenScope, ~/.config/openscope,
// %APPDATA%\OpenScope). Unknown or missing fields fall back to defaults, so
// older files keep loading.
use serde::{Deserialize, Serialize};

/// The Tests section's first script.
pub const EXAMPLE_SCRIPT: &str = "# Приклад: шина 5 В і підтяжка 10 кОм
note \"плата на перевірці\"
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
gen out off";
use std::path::PathBuf;

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(default)]
pub struct Settings {
    pub lang: String,
    pub demo: bool,
    pub alarm_sound: bool,
    pub alarm_notify: bool,
    pub api_port: u16,
    pub api_enabled: bool,
    pub api_allow_control: bool,
    pub scpi_port: u16,
    pub scpi_enabled: bool,
    pub scpi_network: bool,
    pub mqtt_enabled: bool,
    pub mqtt_host: String,
    pub mqtt_port: u16,
    pub mqtt_prefix: String,
    pub mqtt_tls: bool,
    pub mqtt_user: String,
    /// Minimum seconds between MQTT reading publishes (0: every reading).
    pub mqtt_interval_s: f64,
    /// The Tests section's script.
    pub test_script: String,
}

impl Default for Settings {
    fn default() -> Self {
        Settings {
            lang: String::new(),
            demo: false,
            alarm_sound: true,
            alarm_notify: true,
            api_port: 8765,
            api_enabled: false,
            api_allow_control: false,
            scpi_port: 5025,
            scpi_enabled: false,
            scpi_network: false,
            mqtt_enabled: false,
            mqtt_host: String::new(),
            mqtt_port: 1883,
            mqtt_prefix: "openscope".into(),
            mqtt_tls: false,
            mqtt_user: String::new(),
            mqtt_interval_s: 1.0,
            test_script: EXAMPLE_SCRIPT.to_string(),
        }
    }
}

pub fn config_dir() -> Option<PathBuf> {
    directories::ProjectDirs::from("ua", "OpenScope", "OpenScope")
        .map(|d| d.config_dir().to_path_buf())
}

fn path() -> Option<PathBuf> {
    config_dir().map(|d| d.join("settings.json"))
}

impl Settings {
    pub fn load() -> Settings {
        let saved = path().and_then(|p| std::fs::read_to_string(p).ok()).and_then(|s| serde_json::from_str(&s).ok());
        saved.unwrap_or_else(|| {
            let mut s = Settings::default();
            s.import_swift_app();
            s
        })
    }

    /// First start on a Mac that had the Swift app: keep its language and
    /// demo choice (it stored them in UserDefaults of ua.openscope.app).
    fn import_swift_app(&mut self) {
        #[cfg(target_os = "macos")]
        {
            let read = |key: &str| {
                std::process::Command::new("defaults")
                    .args(["read", "ua.openscope.app", key])
                    .output()
                    .ok()
                    .filter(|o| o.status.success())
                    .map(|o| String::from_utf8_lossy(&o.stdout).trim().to_string())
            };
            if let Some(lang) = read("lang") {
                self.lang = lang;
            }
            if let Some(demo) = read("demo") {
                self.demo = demo == "1";
            }
        }
    }

    pub fn save(&self) {
        let Some(p) = path() else { return };
        if let Some(dir) = p.parent() {
            let _ = std::fs::create_dir_all(dir);
        }
        if let Ok(text) = serde_json::to_string_pretty(self) {
            let _ = std::fs::write(p, text);
        }
    }
}
