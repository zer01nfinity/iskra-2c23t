// TODO: the scope section's backend.
use crate::commands::Res;
use crate::App;
use serde_json::Value;
use std::sync::Arc;
use tauri::State;

#[tauri::command]
pub async fn scope(app: State<'_, Arc<App>>, req: Value) -> Res<Value> {
    let _ = (app, req);
    Err("not implemented yet".into())
}
