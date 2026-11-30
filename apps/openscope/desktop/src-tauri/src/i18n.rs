// Texts the backend shows itself (notifications), from the same table as the
// UI (../src/i18n/strings.json, generated from i18n/app.csv).
use serde_json::Value;
use std::sync::{OnceLock, RwLock};

static LANG: RwLock<String> = RwLock::new(String::new());

fn table() -> &'static Value {
    static T: OnceLock<Value> = OnceLock::new();
    T.get_or_init(|| serde_json::from_str(include_str!("../../src/i18n/strings.json")).unwrap_or(Value::Null))
}

pub fn set_lang(code: &str) {
    *LANG.write().unwrap() = code.to_string();
}

/// `t(uk, en)` in the app's language; other languages from the table.
pub fn t(uk: &str, en: &str) -> String {
    let lang = LANG.read().unwrap().clone();
    match lang.as_str() {
        "uk" | "" => uk.to_string(),
        "en" => en.to_string(),
        code => table()["table"][en][code].as_str().unwrap_or(en).to_string(),
    }
}
