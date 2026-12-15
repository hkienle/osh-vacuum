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

/// Starts the app without showing its window: how `caznicos mcp-stdio` starts it for an AI client. The app then serves
/// MCP in the background (no window, no Dock icon on macOS) until the person opens it.
pub const BACKGROUND_ARG: &str = "--background";

/// Builds and runs the app until its window closes.
pub fn run() {
    let background = std::env::args().any(|arg| arg == BACKGROUND_ARG);
    let app = tauri::Builder::default()
        // Must come first: a second launch shows the running window instead of opening another one. Another
        // background start (two AI clients at once) leaves it as it is.
        .plugin(tauri_plugin_single_instance::init(|app, args, _cwd| {
            if !args.iter().any(|arg| arg == BACKGROUND_ARG) {
                show_main_window(app);
            }
        }))
        .plugin(tauri_plugin_store::Builder::default().build())
        .plugin(tauri_plugin_dialog::init())
        .plugin(tauri_plugin_opener::init())
        .manage(transport::Links::default())
        .manage(transport::ble::Central::default())
        .setup(move |app| {
            // The window starts hidden (tauri.conf.json): shown at once when the person started the app.
            if background {
                #[cfg(target_os = "macos")]
                app.set_activation_policy(tauri::ActivationPolicy::Accessory);
            } else {
                show_main_window(app.handle());
            }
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
        .build(tauri::generate_context!())
        .expect("caznic connect could not start");

    app.run(|_app, _event| {
        // Opening the app again from the Finder, the Dock or Spotlight while it runs in the background shows it.
        #[cfg(target_os = "macos")]
        if let tauri::RunEvent::Reopen { .. } = _event {
            show_main_window(_app);
        }
    });
}

fn show_main_window(app: &tauri::AppHandle) {
    // A background start has no Dock icon: it gets one with its window.
    #[cfg(target_os = "macos")]
    let _ = app.set_activation_policy(tauri::ActivationPolicy::Regular);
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
