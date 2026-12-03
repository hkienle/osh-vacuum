//! Files, preferences and links for the webview (the `files`, `prefs` and `openExternal` parts of the Platform).
//!
//! The webview never gets a path or file system access: saving and opening go through native dialogs here, and only
//! the chosen file is written or read. Preferences live in the app's data folder (tauri-plugin-store).

use std::fs;

use serde_json::Value;
use tauri::AppHandle;
use tauri_plugin_dialog::DialogExt;
use tauri_plugin_opener::OpenerExt;
use tauri_plugin_store::StoreExt;
use tokio::sync::oneshot;

const PREFS_FILE: &str = "prefs.json";
/// Configurations and drivers are small; anything bigger is not one of ours.
const MAX_OPEN_BYTES: u64 = 4 * 1024 * 1024;

/// Asks where to save `name` and writes `text` there. Returns false when the user cancelled.
#[tauri::command]
pub async fn file_save(app: AppHandle, name: String, text: String) -> Result<bool, String> {
    let (tx, rx) = oneshot::channel();
    let mut dialog = app.dialog().file().set_file_name(&name);
    if name.ends_with(".json") {
        dialog = dialog.add_filter("JSON", &["json"]);
    }
    dialog.save_file(move |path| {
        let _ = tx.send(path);
    });
    let Some(path) = rx.await.map_err(|_| "The save dialog closed unexpectedly".to_string())? else {
        return Ok(false);
    };
    let path = path.into_path().map_err(|e| e.to_string())?;
    fs::write(&path, text).map_err(|e| format!("Could not save {}: {e}", path.display()))?;
    Ok(true)
}

/// Lets the user pick a file matching `accept` (".json,application/json") and returns its text, or null.
#[tauri::command]
pub async fn file_open(app: AppHandle, accept: String) -> Result<Option<String>, String> {
    let (tx, rx) = oneshot::channel();
    let extensions = extensions(&accept);
    let mut dialog = app.dialog().file();
    if !extensions.is_empty() {
        let refs: Vec<&str> = extensions.iter().map(String::as_str).collect();
        dialog = dialog.add_filter("Supported files", &refs);
    }
    dialog.pick_file(move |path| {
        let _ = tx.send(path);
    });
    let Some(path) = rx.await.map_err(|_| "The open dialog closed unexpectedly".to_string())? else {
        return Ok(None);
    };
    let path = path.into_path().map_err(|e| e.to_string())?;
    let size = fs::metadata(&path).map_err(|e| e.to_string())?.len();
    if size > MAX_OPEN_BYTES {
        return Err(format!("{} is too large to be a configuration or driver", path.display()));
    }
    fs::read_to_string(&path).map(Some).map_err(|e| format!("Could not read {}: {e}", path.display()))
}

#[tauri::command]
pub fn prefs_get(app: AppHandle, key: String) -> Result<Option<Value>, String> {
    let store = app.store(PREFS_FILE).map_err(|e| e.to_string())?;
    Ok(store.get(&key))
}

#[tauri::command]
pub fn prefs_set(app: AppHandle, key: String, value: Value) -> Result<(), String> {
    let store = app.store(PREFS_FILE).map_err(|e| e.to_string())?;
    store.set(key, value);
    store.save().map_err(|e| e.to_string())
}

/// Opens a web link in the system browser. Other schemes are refused: the webview must not launch programs.
#[tauri::command]
pub fn open_external(app: AppHandle, url: String) -> Result<(), String> {
    if !is_web_link(&url) {
        return Err(format!("Only web links can be opened: {url}"));
    }
    app.opener().open_url(url, None::<&str>).map_err(|e| e.to_string())
}

/// File extensions from an HTML `accept` list; MIME types are skipped (".json,application/json" → ["json"]).
pub fn extensions(accept: &str) -> Vec<String> {
    accept
        .split(',')
        .map(str::trim)
        .filter_map(|item| item.strip_prefix('.'))
        .filter(|ext| !ext.is_empty())
        .map(str::to_owned)
        .collect()
}

pub fn is_web_link(url: &str) -> bool {
    url.starts_with("https://") || url.starts_with("http://")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_extensions_from_an_accept_list() {
        assert_eq!(extensions(".json, application/json,.cfg"), ["json", "cfg"]);
        assert!(extensions("application/json").is_empty());
    }

    #[test]
    fn opens_web_links_only() {
        assert!(is_web_link("https://caznic.xyz/docs"));
        assert!(!is_web_link("file:///etc/passwd"));
        assert!(!is_web_link("cursor://anysphere.cursor-deeplink/mcp/install"));
    }
}
