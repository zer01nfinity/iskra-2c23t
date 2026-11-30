// TODO: the system section's backend.
use crate::commands::Res;
use crate::App;
use serde_json::Value;
use std::sync::Arc;
use tauri::State;

#[tauri::command]
pub async fn system(app: State<'_, Arc<App>>, req: Value) -> Res<Value> {
    let _ = (app, req);
    Err("not implemented yet".into())
}

/// Starts the local servers the saved settings enable.
pub fn init(handle: &tauri::AppHandle, app: &Arc<App>) {
    let _ = (handle, app);
}
