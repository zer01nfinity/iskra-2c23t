// The front-panel section: the meter's screen as a PNG (fast compression; a
// 320×240 frame is a few kB, so the UI can mirror it at ~8 fps) and its keys.
use crate::commands::Res;
use crate::App;
use base64::Engine;
use image::codecs::png::{CompressionType, FilterType, PngEncoder};
use image::{ExtendedColorType, ImageEncoder};
use openscope_core::protocol::commands as cmd;
use serde::Deserialize;
use serde_json::{json, Value};
use std::sync::Arc;
use tauri::State;

#[derive(Deserialize)]
#[serde(tag = "op", rename_all = "camelCase")]
enum Op {
    /// {png (base64), width, height}
    Screenshot,
    /// A key; `long` only counts for the keys that have a long press.
    Key { name: String, long: bool },
}

#[tauri::command]
pub async fn front_panel(app: State<'_, Arc<App>>, req: Value) -> Res<Value> {
    let op: Op = serde_json::from_value(req).map_err(|e| e.to_string())?;
    match op {
        Op::Screenshot => {
            let img = app.session.screenshot().await.map_err(|e| e.to_string())?;
            let (w, h) = (img.width, img.height);
            let png = tauri::async_runtime::spawn_blocking(move || {
                let mut png = Vec::with_capacity(32 * 1024);
                PngEncoder::new_with_quality(&mut png, CompressionType::Fast, FilterType::Sub)
                    .write_image(&img.pixels, w as u32, h as u32, ExtendedColorType::Rgba8)
                    .map(|_| png)
            })
            .await
            .map_err(|e| e.to_string())?
            .map_err(|e| e.to_string())?;
            Ok(json!({
                "png": base64::engine::general_purpose::STANDARD.encode(png),
                "width": w,
                "height": h,
            }))
        }
        Op::Key { name, long } => {
            if !cmd::KEYS.contains(&name.as_str()) {
                return Err(format!("unknown key {name}"));
            }
            let long = long && cmd::LONG_KEYS.contains(&name.as_str());
            app.session.send(&cmd::key(&name, long)).await.map_err(|e| e.to_string())?;
            Ok(Value::Null)
        }
    }
}
