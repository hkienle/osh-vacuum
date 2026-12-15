//! AI access over MCP (PLAN §8.3–8.5): the server, the bridge to the webview, client setup and the stdio proxy.
//!
//! Commands for the webview's `McpHost` (shells/desktop/src/mcp-host.ts):
//! `mcp_set_manifest` announces the tools, `mcp_result` answers a call that arrived as an "mcp:call" event,
//! `mcp_status`, `mcp_clients` and `mcp_install` feed the AI access panel on the Connect screen.

pub mod bridge;
pub mod claude;
pub mod cli;
pub mod endpoint;
pub mod entries;
pub mod install;
pub mod server;
pub mod stdio;

use std::fs;
use std::io::{self, Write};
use std::path::Path;
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::Duration;

use serde::Serialize;
use serde_json::Value;
use tauri::{AppHandle, Emitter, Manager, State};
use tauri_plugin_dialog::{DialogExt, MessageDialogButtons};
use tauri_plugin_opener::OpenerExt;
use tokio::sync::{oneshot, watch};

use bridge::{Bridge, CallRequest, Status, ToolEntry, ToolError, Webview};
use entries::{Places, State as EntryState};
use install::{Install, Launch};

/// The argument that turns the binary into the stdio proxy.
pub const STDIO_COMMAND: &str = "mcp-stdio";
pub const DEFAULT_PORT: u16 = 47821;
/// How long `mcp_status` waits for the server to come up before answering without a URL.
const START_WAIT: Duration = Duration::from_secs(3);
/// How often the status is re-sent, so the client count drops when clients go quiet.
const STATUS_REFRESH: Duration = Duration::from_secs(30);

/// The bridge, and the server's URL once it listens (or why it could not start).
pub struct McpState {
    bridge: Arc<Bridge>,
    endpoint: watch::Sender<Option<Result<String, String>>>,
    /// Set once the old Claude entry was retired (or tried): Claude's settings file is written at most once per start.
    retired: Arc<AtomicBool>,
}

/// The webview, reached through Tauri events.
struct TauriWebview(AppHandle);

impl Webview for TauriWebview {
    fn call(&self, request: &CallRequest) -> Result<(), String> {
        self.0.emit("mcp:call", request).map_err(|e| e.to_string())
    }

    fn status(&self, status: &Status) {
        let _ = self.0.emit("mcp:status", status);
    }

    fn cancel(&self, call_id: u64) {
        let _ = self.0.emit("mcp:cancel", serde_json::json!({ "callId": call_id }));
    }
}

/// Creates the bridge and starts the server in the background.
pub fn start(app: &AppHandle) {
    let bridge = Arc::new(Bridge::new(Box::new(TauriWebview(app.clone()))));
    let address = watch::Sender::new(None);
    app.manage(McpState { bridge: Arc::clone(&bridge), endpoint: address.clone(), retired: Arc::default() });
    tauri::async_runtime::spawn(async move {
        let started = server::serve(Arc::clone(&bridge), DEFAULT_PORT).await.map(|addr| {
            let url = server::url(addr);
            if let Err(error) = endpoint::write(&endpoint::Endpoint { url: url.clone(), port: addr.port() }) {
                log::warn!("could not record the MCP address for mcp-stdio: {error}");
            }
            bridge.set_running(true);
            url
        });
        let running = started.is_ok();
        if let Err(error) = &started {
            log::error!("MCP server did not start: {error}");
        }
        address.send_replace(Some(started));
        if running {
            refresh_status(bridge).await;
        }
    });
}

async fn refresh_status(bridge: Arc<Bridge>) {
    let mut ticks = tokio::time::interval(STATUS_REFRESH);
    loop {
        ticks.tick().await;
        bridge.publish_status();
    }
}

#[tauri::command]
pub fn mcp_set_manifest(tools: Vec<ToolEntry>, state: State<'_, McpState>) {
    state.bridge.set_tools(tools);
}

/// The webview's answer to an "mcp:call" event.
#[tauri::command]
pub fn mcp_result(call_id: u64, ok: bool, result: Option<Value>, error: Option<ToolError>, state: State<'_, McpState>) {
    let outcome = if ok {
        Ok(result.unwrap_or(Value::Null))
    } else {
        Err(error.unwrap_or_else(|| ToolError::new("internal", "The command failed", None)))
    };
    state.bridge.resolve(call_id, outcome);
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
pub struct StatusReply {
    #[serde(flatten)]
    status: Status,
    #[serde(skip_serializing_if = "Option::is_none")]
    url: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    error: Option<String>,
}

#[tauri::command]
pub async fn mcp_status(state: State<'_, McpState>) -> Result<StatusReply, String> {
    let endpoint = endpoint(&state).await;
    let (url, error) = match endpoint {
        Some(Ok(url)) => (Some(url), None),
        Some(Err(error)) => (None, Some(error)),
        None => (None, None),
    };
    Ok(StatusReply { status: state.bridge.status(), url, error })
}

/// The rows of the AI access panel, with what each client already has. When Claude has our extension, the entry the
/// earlier setup wrote into Claude's settings is retired here (`retire_old_claude_entry`), once per app start.
#[tauri::command]
pub async fn mcp_clients(state: State<'_, McpState>) -> Result<Vec<install::ClientSetup>, String> {
    let retired = Arc::clone(&state.retired);
    tauri::async_runtime::spawn_blocking(move || {
        let launch = Launch::current()?;
        let places = Places::current();
        if let Some(places) = &places {
            retire_old_claude_entry(places, &launch, &retired);
        }
        Ok(install::clients(&launch, |client| places.as_ref().and_then(|p| entries::state(p, client, &launch))))
    })
    .await
    .map_err(|e| e.to_string())?
}

#[derive(Serialize)]
pub struct InstallReply {
    ok: bool,
    message: String,
}

impl InstallReply {
    fn new(ok: bool, message: impl Into<String>) -> Self {
        Self { ok, message: message.into() }
    }
}

/// Connect: opens the client's install link or Claude's install dialog, or runs the client's own `mcp add`. A
/// command-line client's entry of our name that is not ours is replaced only after the user agreed.
#[tauri::command]
pub async fn mcp_install(client: String, app: AppHandle) -> Result<InstallReply, String> {
    let launch = Launch::current()?;
    if let Err(message) = install::check_installed(&launch.exe) {
        return Ok(InstallReply::new(false, message));
    }
    let name = install::label(&client);
    let places = Places::current().ok_or("No home folder")?;
    match install::install_for(&client, &launch) {
        None => Ok(InstallReply::new(false, format!("{name} has no one-click setup. Copy the setup instead."))),
        Some(Install::Link(link)) => Ok(if open(&app, &link) {
            InstallReply::new(true, format!("{name} opened. Confirm there to add caznic connect."))
        } else {
            InstallReply::new(false, format!("{name} does not seem to be installed. Copy the setup instead."))
        }),
        Some(Install::ClaudeExtension) => connect_claude(&app, &places, &launch),
        Some(Install::Cli { tool }) => {
            let existing = entries::state(&places, &client, &launch);
            if existing == Some(EntryState::Foreign) {
                let question = format!(
                    "{name} already has a server named “{}” that does not start caznic connect. Replace it with caznic connect?",
                    launch.name
                );
                if !confirm(&app, &format!("Replace the entry in {name}?"), question, "Replace").await {
                    return Ok(InstallReply::new(false, format!("Cancelled. {name} was not changed.")));
                }
            }
            let result =
                tauri::async_runtime::spawn_blocking(move || connect_cli(&client, tool, &launch, existing.is_some()))
                    .await
                    .map_err(|e| e.to_string())?;
            Ok(result
                .map_or_else(|message| InstallReply::new(false, message), |message| InstallReply::new(true, message)))
        }
    }
}

/// Claude Code, Codex, Gemini CLI: finds the tool, then `cli::connect`.
fn connect_cli(client: &str, tool: &str, launch: &Launch, has_entry: bool) -> Result<String, String> {
    let name = install::label(client);
    let found = cli::find(tool)
        .ok_or_else(|| format!("{name} was not found on this computer. Copy the command and run it in a terminal."))?;
    cli::connect(&found, client, launch, has_entry)
}

/// Writes the Claude extension into the app's cache folder and opens it with Claude, which asks to install it.
fn connect_claude(app: &AppHandle, places: &Places, launch: &Launch) -> Result<InstallReply, String> {
    let installed = entries::claude_extension_versions(places, &launch.name);
    let version = &app.package_info().version;
    let bytes =
        claude::bundle(launch, &claude::bundle_version([version.major, version.minor, version.patch], &installed))?;
    let folder = app.path().app_cache_dir().map_err(|e| e.to_string())?;
    fs::create_dir_all(&folder).map_err(|e| format!("Could not write the Claude extension: {e}"))?;
    let path = folder.join(claude::file_name(launch));
    fs::write(&path, bytes).map_err(|e| format!("Could not write the Claude extension: {e}"))?;
    if !open_with_claude(app, &path) {
        return Ok(InstallReply::new(false, "Claude was not found on this computer. Copy the setup instead."));
    }
    let mut message = if installed.is_empty() {
        "Claude opened. Click Install there."
    } else {
        "Claude opened. Click Update there, then Install."
    }
    .to_owned();
    if entries::old_claude_entry(places, launch).is_some() {
        message.push_str(" caznic connect then removes the entry it wrote into Claude's settings earlier.");
    }
    Ok(InstallReply::new(true, message))
}

/// Once Claude has our extension, the entry the earlier setup wrote into `claude_desktop_config.json` would start a
/// second CaznicOS server: it is removed (only ours, by what it starts) and nothing else in the file changes, keeping
/// a backup next to the file. The panel asks on every window focus, but the file is written at most once per app
/// start (`done`): the first time Claude has the extension and the entry is still there.
fn retire_old_claude_entry(places: &Places, launch: &Launch, done: &AtomicBool) {
    if done.load(Ordering::SeqCst) || entries::claude_extension_versions(places, &launch.name).is_empty() {
        return;
    }
    let Some((file, text)) = entries::old_claude_entry(places, launch) else { return };
    done.store(true, Ordering::SeqCst);
    let Some(cleaned) = entries::without_entry(&text, &launch.name) else { return };
    let written = fs::write(file.with_extension("json.bak"), &text).and_then(|()| replace_file(&file, &cleaned));
    match written {
        Ok(()) => log::info!("removed the earlier caznic connect entry from {}", file.display()),
        Err(error) => log::warn!("could not remove the earlier caznic connect entry from {}: {error}", file.display()),
    }
}

/// Puts `text` in place of `file` in one step: written to a new file in the same folder as the file's target (a
/// symlink is followed and stays), then renamed over it. Claude never reads a half-written file, and a failed write
/// leaves the old one.
fn replace_file(file: &Path, text: &str) -> io::Result<()> {
    let target = fs::canonicalize(file)?;
    let folder = target.parent().ok_or_else(|| io::Error::other("no folder"))?;
    let name = target.file_name().unwrap_or_default().to_string_lossy();
    let temp = folder.join(format!(".{name}.caznicos-{}", std::process::id()));
    let written = (|| {
        let mut out = fs::File::create(&temp)?;
        out.write_all(text.as_bytes())?;
        out.sync_all()?;
        fs::set_permissions(&temp, fs::metadata(&target)?.permissions())?;
        fs::rename(&temp, &target)
    })();
    if written.is_err() {
        let _ = fs::remove_file(&temp);
    }
    written
}

/// Opens an install link. On macOS through `open`, whose exit status says whether any app takes the link.
fn open(app: &AppHandle, target: &str) -> bool {
    if cfg!(target_os = "macos") {
        return run_open(&[target]);
    }
    app.opener().open_url(target, None::<&str>).is_ok()
}

fn open_with_claude(app: &AppHandle, file: &Path) -> bool {
    if cfg!(target_os = "macos") {
        return run_open(&["-b", claude::CLAUDE_BUNDLE_ID, &file.to_string_lossy()]);
    }
    app.opener().open_path(file.to_string_lossy(), None::<&str>).is_ok()
}

fn run_open(args: &[&str]) -> bool {
    std::process::Command::new("/usr/bin/open")
        .args(args)
        .stdin(std::process::Stdio::null())
        .stdout(std::process::Stdio::null())
        .stderr(std::process::Stdio::null())
        .status()
        .is_ok_and(|s| s.success())
}

async fn confirm(app: &AppHandle, title: &str, question: String, button: &str) -> bool {
    let (tx, rx) = oneshot::channel();
    app.dialog()
        .message(question)
        .title(title)
        .buttons(MessageDialogButtons::OkCancelCustom(button.into(), "Cancel".into()))
        .show(move |confirmed| {
            let _ = tx.send(confirmed);
        });
    rx.await.unwrap_or(false)
}

async fn endpoint(state: &McpState) -> Option<Result<String, String>> {
    let mut receiver = state.endpoint.subscribe();
    let ready = tokio::time::timeout(START_WAIT, receiver.wait_for(Option::is_some)).await;
    ready.ok().and_then(|value| value.ok().and_then(|v| v.clone()))
}

// Its only test needs symlinks (unix); on Windows the whole module would be unused.
#[cfg(all(test, unix))]
mod tests {
    use super::*;
    use crate::mcp::install::tests::launch;

    const EXTENSION: &str = r#"{"extensions":{"local.mcpb.caznicos.caznicos":{"version":"0.1.1","manifest":{"name":"caznicos","server":{"mcp_config":{"command":"/Applications/CaznicOS.app/Contents/MacOS/caznicos","args":["mcp-stdio"]}}}}}}"#;
    const SETTINGS: &str = "{\n  \"mcpServers\": {\n    \"caznicos\": {\"command\": \"/x/caznicos\", \"args\": [\"mcp-stdio\"]},\n    \"files\": {\"command\": \"npx\"}\n  },\n  \"zoom\": 1.50,\n  \"big\": 12345678901234567890\n}\n";
    const CLEANED: &str = "{\n  \"mcpServers\": {\n    \"files\": {\"command\": \"npx\"}\n  },\n  \"zoom\": 1.50,\n  \"big\": 12345678901234567890\n}\n";

    #[test]
    fn retires_the_old_claude_entry_in_place_once_per_start() {
        let home = tempfile::tempdir().unwrap();
        let places = Places::under(home.path(), &home.path().join("Library/Application Support"));
        let claude = places.claude();
        fs::create_dir_all(&claude).unwrap();
        // The settings file is a symlink into a dotfiles folder; it must stay one.
        let dotfiles = home.path().join("dotfiles");
        fs::create_dir_all(&dotfiles).unwrap();
        let target = dotfiles.join("claude.json");
        fs::write(&target, SETTINGS).unwrap();
        let link = claude.join("claude_desktop_config.json");
        std::os::unix::fs::symlink(&target, &link).unwrap();

        let done = AtomicBool::new(false);
        retire_old_claude_entry(&places, &launch(), &done);
        assert_eq!(fs::read_to_string(&target).unwrap(), SETTINGS, "Claude has no extension yet");
        assert!(!done.load(Ordering::SeqCst));

        fs::write(claude.join("extensions-installations.json"), EXTENSION).unwrap();
        retire_old_claude_entry(&places, &launch(), &done);
        assert_eq!(fs::read_to_string(&target).unwrap(), CLEANED);
        assert!(fs::symlink_metadata(&link).unwrap().file_type().is_symlink());
        assert_eq!(fs::read_to_string(claude.join("claude_desktop_config.json.bak")).unwrap(), SETTINGS);
        assert_eq!(fs::read_dir(&dotfiles).unwrap().count(), 1, "no temporary file left");

        // Claude wrote the entry back: not touched again until the next start.
        fs::write(&target, SETTINGS).unwrap();
        retire_old_claude_entry(&places, &launch(), &done);
        assert_eq!(fs::read_to_string(&target).unwrap(), SETTINGS);
        retire_old_claude_entry(&places, &launch(), &AtomicBool::new(false));
        assert_eq!(fs::read_to_string(&target).unwrap(), CLEANED);
    }
}
