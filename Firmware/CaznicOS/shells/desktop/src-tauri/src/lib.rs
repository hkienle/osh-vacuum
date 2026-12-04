//! CaznicOS desktop shell (PLAN §8): the shared React app in a Tauri window, with native USB and Bluetooth links,
//! a native flasher and the MCP server that lets an AI drive the app.
//!
//! The webview only sees the commands registered below. It has no file system or shell access: files go through
//! native dialogs (`files`), links open in the system browser (`files::open_external`).

pub mod files;
pub mod flash;
pub mod mcp;
pub mod transport;

use tauri::Manager;

/// The bundle identifier, also used for the app's data folder. Kept equal to `identifier` in tauri.conf.json.
pub const IDENTIFIER: &str = "xyz.caznic.os";

/// Builds and runs the app until its window closes.
pub fn run() {
    tauri::Builder::default()
        // Must come first: a second launch focuses the running window instead of opening another one.
        .plugin(tauri_plugin_single_instance::init(|app, _args, _cwd| show_main_window(app)))
        .plugin(tauri_plugin_store::Builder::default().build())
        .plugin(tauri_plugin_dialog::init())
        .plugin(tauri_plugin_opener::init())
        .manage(transport::Links::default())
        .manage(transport::ble::Central::default())
        .setup(|app| {
            mcp::start(app.handle());
            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            transport::transport_list,
            transport::transport_open,
            transport::transport_write,
            transport::transport_close,
            flash::flash_manifest,
            flash::flash_start,
            files::file_save,
            files::file_open,
            files::prefs_get,
            files::prefs_set,
            files::open_external,
            mcp::mcp_set_manifest,
            mcp::mcp_result,
            mcp::mcp_status,
            mcp::mcp_clients,
            mcp::mcp_install,
        ])
        .run(tauri::generate_context!())
        .expect("CaznicOS could not start");
}

fn show_main_window(app: &tauri::AppHandle) {
    if let Some(window) = app.get_webview_window("main") {
        let _ = window.unminimize();
        let _ = window.show();
        let _ = window.set_focus();
    }
}

#[cfg(test)]
mod tests {
    use serde_json::Value;

    fn json(path: &str) -> Value {
        serde_json::from_str(&std::fs::read_to_string(path).unwrap()).unwrap()
    }

    #[test]
    fn identifier_and_version_match_the_project() {
        let config = json("tauri.conf.json");
        assert_eq!(config["identifier"], super::IDENTIFIER, "the data folder of mcp-stdio must match the app's");
        assert_eq!(
            json("../../../package.json")["version"],
            env!("CARGO_PKG_VERSION"),
            "one version for the whole project"
        );
    }
}
