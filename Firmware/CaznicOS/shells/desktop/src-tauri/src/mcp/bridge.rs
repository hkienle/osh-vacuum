//! The bridge between the MCP server and the App API in the webview (PLAN §8.3).
//!
//! The webview announces the tool list (generated from the App API registry) and runs every call through
//! `api.execute(name, args, 'ai')`, so an AI goes through exactly the same commands, checks and activity log as a
//! click. A call is an event to the webview plus a oneshot that `resolve` completes when the webview answers.

use std::collections::HashMap;
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

use serde::{Deserialize, Serialize};
use serde_json::{Map, Value};
use tokio::sync::{oneshot, watch};

/// How long `tools/list` waits for the webview to announce its tools after the app started.
const TOOLS_WAIT: Duration = Duration::from_secs(5);
const CALL_TIMEOUT: Duration = Duration::from_secs(30);
/// Flashing waits for the user's confirmation and then writes several megabytes.
const FLASH_TIMEOUT: Duration = Duration::from_secs(180);
/// Driver packages: the first build loads the compiler (about 100 MB), a code package's test runs on the device for up
/// to 30 s after its upload, and an install uploads the module and waits for the user's confirmation.
const DRIVER_TIMEOUT: Duration = Duration::from_secs(180);
/// A client counts as connected while it called within this window.
const CLIENT_WINDOW: Duration = Duration::from_secs(10 * 60);

/// One tool as the webview announces it (`ToolManifestEntry` in app/src/api/registry.ts).
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ToolEntry {
    pub name: String,
    pub title: String,
    pub description: String,
    pub input_schema: Map<String, Value>,
    pub annotations: Annotations,
}

#[derive(Debug, Clone, Copy, PartialEq, Default, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Annotations {
    pub read_only_hint: bool,
    pub destructive_hint: bool,
    pub idempotent_hint: bool,
    pub open_world_hint: bool,
}

/// A failed call, shaped like the app's `AppError` (`{code, message, hint}`).
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct ToolError {
    pub code: String,
    pub message: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub hint: Option<String>,
}

impl ToolError {
    pub fn new(code: &str, message: impl Into<String>, hint: Option<&str>) -> Self {
        Self { code: code.into(), message: message.into(), hint: hint.map(Into::into) }
    }
}

/// The event payload of "mcp:call".
#[derive(Debug, Clone, PartialEq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct CallRequest {
    pub call_id: u64,
    pub name: String,
    pub args: Value,
}

/// What the app shows about AI access (`McpStatus` in app/src/platform.ts).
#[derive(Debug, Clone, PartialEq, Default, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct Status {
    pub running: bool,
    pub clients: usize,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub last_call_at: Option<u64>,
}

/// The webview as the bridge sees it. Implemented over Tauri events in mcp/mod.rs, and by a fake in tests.
pub trait Webview: Send + Sync + 'static {
    /// Asks the webview to run a tool; it answers through `Bridge::resolve`.
    fn call(&self, request: &CallRequest) -> Result<(), String>;
    /// Reports a change of the AI access status.
    fn status(&self, status: &Status);
    /// Tells the webview that a call timed out, so a question it still waits on is withdrawn and never runs later.
    fn cancel(&self, call_id: u64);
}

pub type Outcome = Result<Value, ToolError>;

#[derive(Default)]
struct Activity {
    clients: HashMap<String, Instant>,
    last_call_at: Option<u64>,
}

pub struct Bridge {
    webview: Box<dyn Webview>,
    tools: watch::Sender<Option<Arc<Vec<ToolEntry>>>>,
    pending: Mutex<HashMap<u64, oneshot::Sender<Outcome>>>,
    next_id: AtomicU64,
    running: AtomicBool,
    activity: Mutex<Activity>,
}

impl Bridge {
    pub fn new(webview: Box<dyn Webview>) -> Self {
        Self {
            webview,
            tools: watch::Sender::new(None),
            pending: Mutex::default(),
            next_id: AtomicU64::new(1),
            running: AtomicBool::new(false),
            activity: Mutex::default(),
        }
    }

    /// Stores the tool list the webview announced (on start and after a reload).
    pub fn set_tools(&self, tools: Vec<ToolEntry>) {
        self.tools.send_replace(Some(Arc::new(tools)));
    }

    /// The announced tools; waits a little for a webview that is still starting.
    pub async fn tools(&self) -> Result<Arc<Vec<ToolEntry>>, ToolError> {
        let mut receiver = self.tools.subscribe();
        let ready = tokio::time::timeout(TOOLS_WAIT, receiver.wait_for(Option::is_some)).await;
        match ready {
            Ok(Ok(tools)) => Ok(Arc::clone(tools.as_ref().expect("checked by wait_for"))),
            _ => Err(ToolError::new(
                "not_ready",
                "The caznic connect window is not ready yet.",
                Some("Open caznic connect and try again."),
            )),
        }
    }

    /// Runs a tool in the webview and waits for its result.
    pub async fn call(&self, name: &str, args: Value, client: Option<&str>) -> Outcome {
        let tools = self.tools().await?;
        if !tools.iter().any(|tool| tool.name == name) {
            return Err(ToolError::new(
                "unknown_cmd",
                format!("Unknown tool \"{name}\""),
                Some("List the tools again."),
            ));
        }
        self.note_call(client);

        let call_id = self.next_id.fetch_add(1, Ordering::SeqCst);
        let (sender, receiver) = oneshot::channel();
        self.pending().insert(call_id, sender);
        if let Err(error) = self.webview.call(&CallRequest { call_id, name: name.into(), args }) {
            self.pending().remove(&call_id);
            return Err(ToolError::new(
                "not_ready",
                format!("Could not reach the caznic connect window: {error}"),
                None,
            ));
        }

        match tokio::time::timeout(timeout_for(name), receiver).await {
            Ok(Ok(outcome)) => outcome,
            Ok(Err(_)) => Err(ToolError::new("not_ready", "The caznic connect window closed during the call.", None)),
            Err(_) => {
                self.pending().remove(&call_id);
                self.webview.cancel(call_id);
                Err(ToolError::new(
                    "timeout",
                    format!("{name} did not finish in time."),
                    Some("Check the app; the user may have to answer a question there."),
                ))
            }
        }
    }

    /// Completes a pending call. Returns false for an unknown (or timed out) call.
    pub fn resolve(&self, call_id: u64, outcome: Outcome) -> bool {
        match self.pending().remove(&call_id) {
            Some(sender) => sender.send(outcome).is_ok(),
            None => false,
        }
    }

    pub fn set_running(&self, running: bool) {
        self.running.store(running, Ordering::SeqCst);
        self.publish_status();
    }

    /// Sends the current status to the webview. Called after every change, and periodically so that clients that
    /// went quiet drop out of the count.
    pub fn publish_status(&self) {
        self.webview.status(&self.status());
    }

    pub fn status(&self) -> Status {
        let mut activity = self.activity.lock().expect("activity lock");
        activity.clients.retain(|_, seen| seen.elapsed() < CLIENT_WINDOW);
        Status {
            running: self.running.load(Ordering::SeqCst),
            clients: activity.clients.len(),
            last_call_at: activity.last_call_at,
        }
    }

    fn note_call(&self, client: Option<&str>) {
        {
            let mut activity = self.activity.lock().expect("activity lock");
            activity.clients.insert(client.unwrap_or("MCP client").to_owned(), Instant::now());
            activity.last_call_at = Some(unix_ms());
        }
        self.publish_status();
    }

    fn pending(&self) -> std::sync::MutexGuard<'_, HashMap<u64, oneshot::Sender<Outcome>>> {
        self.pending.lock().expect("pending lock")
    }
}

fn timeout_for(tool: &str) -> Duration {
    match tool {
        "firmware_flash" => FLASH_TIMEOUT,
        "drivers_build" | "drivers_test" | "drivers_install" => DRIVER_TIMEOUT,
        _ => CALL_TIMEOUT,
    }
}

fn unix_ms() -> u64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_millis() as u64).unwrap_or(0)
}

#[cfg(test)]
pub mod tests {
    use super::*;
    use serde_json::json;

    /// Records what the bridge sends to the webview.
    #[derive(Default, Clone)]
    pub struct FakeWebview {
        pub calls: Arc<Mutex<Vec<CallRequest>>>,
        pub statuses: Arc<Mutex<Vec<Status>>>,
        pub cancelled: Arc<Mutex<Vec<u64>>>,
    }

    impl Webview for FakeWebview {
        fn call(&self, request: &CallRequest) -> Result<(), String> {
            self.calls.lock().unwrap().push(request.clone());
            Ok(())
        }
        fn status(&self, status: &Status) {
            self.statuses.lock().unwrap().push(status.clone());
        }
        fn cancel(&self, call_id: u64) {
            self.cancelled.lock().unwrap().push(call_id);
        }
    }

    pub fn tool(name: &str) -> ToolEntry {
        ToolEntry {
            name: name.into(),
            title: name.into(),
            description: format!("Does {name}"),
            input_schema: json!({"type": "object", "properties": {}}).as_object().unwrap().clone(),
            annotations: Annotations::default(),
        }
    }

    fn bridge() -> (Arc<Bridge>, FakeWebview) {
        let webview = FakeWebview::default();
        let bridge = Arc::new(Bridge::new(Box::new(webview.clone())));
        bridge.set_tools(vec![tool("device_status"), tool("firmware_flash")]);
        (bridge, webview)
    }

    #[tokio::test]
    async fn forwards_a_call_and_returns_the_webview_answer() {
        let (bridge, webview) = bridge();
        let call = tokio::spawn({
            let bridge = Arc::clone(&bridge);
            async move { bridge.call("device_status", json!({}), Some("Claude Code")).await }
        });
        tokio::task::yield_now().await;
        while webview.calls.lock().unwrap().is_empty() {
            tokio::task::yield_now().await;
        }
        let request = webview.calls.lock().unwrap()[0].clone();
        assert_eq!(request.name, "device_status");
        assert!(bridge.resolve(request.call_id, Ok(json!({"motor": "off"}))));
        assert_eq!(call.await.unwrap(), Ok(json!({"motor": "off"})));
        assert_eq!(bridge.status().clients, 1);
        assert!(bridge.status().last_call_at.is_some());
    }

    #[tokio::test]
    async fn refuses_unknown_tools_without_bothering_the_webview() {
        let (bridge, webview) = bridge();
        let error = bridge.call("format_disk", json!({}), None).await.unwrap_err();
        assert_eq!(error.code, "unknown_cmd");
        assert!(webview.calls.lock().unwrap().is_empty());
    }

    #[tokio::test(start_paused = true)]
    async fn says_so_when_the_window_never_announced_its_tools() {
        let bridge = Bridge::new(Box::new(FakeWebview::default()));
        let error = bridge.call("device_status", json!({}), None).await.unwrap_err();
        assert_eq!(error.code, "not_ready");
    }

    #[tokio::test(start_paused = true)]
    async fn times_out_and_forgets_the_call() {
        let (bridge, webview) = bridge();
        let error = bridge.call("device_status", json!({}), None).await.unwrap_err();
        assert_eq!(error.code, "timeout");
        let call_id = webview.calls.lock().unwrap()[0].call_id;
        assert_eq!(*webview.cancelled.lock().unwrap(), [call_id]);
        assert!(!bridge.resolve(call_id, Ok(Value::Null)), "a late answer is dropped");
    }

    #[test]
    fn gives_flashing_more_time() {
        assert!(timeout_for("firmware_flash") > timeout_for("graph_connect"));
    }

    #[test]
    fn gives_driver_builds_tests_and_installs_more_time() {
        for tool in ["drivers_build", "drivers_test", "drivers_install"] {
            assert!(timeout_for(tool) > timeout_for("drivers_validate"), "{tool}");
        }
    }
}
