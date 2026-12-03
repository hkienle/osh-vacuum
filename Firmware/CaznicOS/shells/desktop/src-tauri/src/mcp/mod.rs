//! AI access over MCP (PLAN §8.3–8.5): the server, the bridge to the webview, client setup and the stdio proxy.
//!
//! Commands for the webview's `McpHost` (shells/desktop/src/mcp-host.ts):
//! `mcp_set_manifest` announces the tools, `mcp_result` answers a call that arrived as an "mcp:call" event,
//! `mcp_status`, `mcp_clients` and `mcp_install` feed the AI access panel on the Connect screen.

pub mod bridge;
pub mod endpoint;
pub mod install;
pub mod server;
pub mod stdio;

use std::fs;
use std::sync::Arc;
use std::time::Duration;

use serde::Serialize;
use serde_json::Value;
use tauri::{AppHandle, Emitter, Manager, State};
use tauri_plugin_dialog::{DialogExt, MessageDialogButtons};
use tauri_plugin_opener::OpenerExt;
use tokio::sync::{oneshot, watch};

use bridge::{Bridge, CallRequest, Status, ToolEntry, ToolError, Webview};
use install::Install;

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
    app.manage(McpState { bridge: Arc::clone(&bridge), endpoint: address.clone() });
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

#[tauri::command]
pub async fn mcp_clients(state: State<'_, McpState>) -> Result<Vec<install::ClientSetup>, String> {
    let url = server_url(&state).await?;
    Ok(install::clients(&url, &exe_path()?))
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

/// One-click install: opens the client's deep link, or edits Claude Desktop's settings after the user confirmed.
#[tauri::command]
pub async fn mcp_install(client: String, app: AppHandle, state: State<'_, McpState>) -> Result<InstallReply, String> {
    let url = server_url(&state).await?;
    match install::install_for(&client, &url) {
        Some(Install::OpenLink(link)) => match app.opener().open_url(link, None::<&str>) {
            Ok(()) => Ok(InstallReply::new(true, "Opened. Confirm in the other app.")),
            Err(_) => Ok(InstallReply::new(false, "That app does not seem to be installed. Copy the setup instead.")),
        },
        Some(Install::ClaudeDesktopConfig) => install_claude_desktop(&app).await,
        None => Ok(InstallReply::new(false, "This app has no one-click setup. Copy the command instead.")),
    }
}

async fn install_claude_desktop(app: &AppHandle) -> Result<InstallReply, String> {
    let Some(path) = install::claude_desktop_config() else {
        return Ok(InstallReply::new(false, "Claude Desktop was not found on this computer."));
    };
    let exe = exe_path()?;
    let existing = fs::read_to_string(&path).ok();
    let merged = match install::merge_claude_desktop(existing.as_deref(), &exe) {
        Ok(merged) => merged,
        Err(message) => return Ok(InstallReply::new(false, message)),
    };

    let question = format!(
        "CaznicOS adds this entry to\n{}\n\n\"{}\": {{ \"command\": \"{exe}\", \"args\": [\"{STDIO_COMMAND}\"] }}\n\nThe current file is kept as a backup next to it.",
        path.display(),
        install::SERVER_NAME,
    );
    let (tx, rx) = oneshot::channel();
    app.dialog()
        .message(question)
        .title("Add CaznicOS to Claude Desktop?")
        .buttons(MessageDialogButtons::OkCancelCustom("Add".into(), "Cancel".into()))
        .show(move |confirmed| {
            let _ = tx.send(confirmed);
        });
    if !rx.await.unwrap_or(false) {
        return Ok(InstallReply::new(false, "Cancelled. Claude Desktop was not changed."));
    }

    if existing.is_some() {
        let backup = path.with_extension("json.bak");
        fs::copy(&path, &backup).map_err(|e| format!("Could not keep a backup at {}: {e}", backup.display()))?;
    }
    fs::write(&path, merged).map_err(|e| format!("Could not write {}: {e}", path.display()))?;
    Ok(InstallReply::new(true, "Added. Restart Claude Desktop to use CaznicOS."))
}

/// The server URL; waits briefly while the server is still starting.
async fn server_url(state: &McpState) -> Result<String, String> {
    match endpoint(state).await {
        Some(result) => result,
        None => Err("The AI access server is still starting".into()),
    }
}

async fn endpoint(state: &McpState) -> Option<Result<String, String>> {
    let mut receiver = state.endpoint.subscribe();
    let ready = tokio::time::timeout(START_WAIT, receiver.wait_for(Option::is_some)).await;
    ready.ok().and_then(|value| value.ok().and_then(|v| v.clone()))
}

fn exe_path() -> Result<String, String> {
    std::env::current_exe().map(|p| p.display().to_string()).map_err(|e| e.to_string())
}
