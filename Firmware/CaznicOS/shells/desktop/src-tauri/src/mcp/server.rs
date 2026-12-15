//! The MCP server (PLAN §8.3): Streamable HTTP on 127.0.0.1, path /mcp, default port 47821 (the next free one if
//! that is taken).
//!
//! The handler is written by hand instead of with rmcp's `#[tool]` macros, because the tools are not known at compile
//! time: they come from the App API registry in the webview. DNS-rebinding protection comes from rmcp: only loopback
//! `Host` headers are accepted, and any request that carries an `Origin` (a web page) is refused.
//!
//! The tool list is fixed for an app version, so `tools.listChanged` is not announced: a client that asks before the
//! window has announced the tools simply waits a moment (see `Bridge::tools`).

use std::net::{Ipv4Addr, SocketAddr};
use std::sync::Arc;

use rmcp::model::{
    CallToolRequestParams, CallToolResponse, CallToolResult, Implementation, ListToolsResult, PaginatedRequestParams,
    ServerCapabilities, ServerConfig, Tool, ToolAnnotations,
};
use rmcp::service::RequestContext;
use rmcp::transport::streamable_http_server::session::local::LocalSessionManager;
use rmcp::transport::streamable_http_server::{StreamableHttpServerConfig, StreamableHttpService};
use rmcp::{ErrorData, RoleServer, ServerHandler};
use serde_json::{Value, json};
use tokio::net::TcpListener;

use super::bridge::{Bridge, ToolEntry};

/// How many ports after the default are tried before giving up.
pub const PORT_ATTEMPTS: u16 = 20;
pub const PATH: &str = "/mcp";

/// How a model should work with caznic connect; sent to the client as the server instructions.
pub const INSTRUCTIONS: &str = "\
caznic connect configures a caznic vacuum's controller board, which runs CaznicOS. Everything you do is visible to the user in caznic connect.
- Start with device_status and graph_get (with problems) to see what is connected and what runs.
- Edit the working graph with small commands (graph_add_node, graph_connect, graph_set_params) instead of graph_set.
- After each edit, check the problems graph_get or graph_validate reports and fix them before moving on.
- Verify behaviour with live_read or live_watch; use live_press_button to try the controls.
- Edits are a preview on the device. Ask the user before configs_save unless they asked for the change to be kept.
- device_stop always stops the motor. Never work around a safety stop or a fault; explain it to the user instead.
- For I2C modules: i2c_scan, then drivers_guide before writing a driver, drivers_validate, drivers_test, drivers_install.";

/// One MCP session's handler. Cheap to clone: all state lives in the bridge.
#[derive(Clone)]
pub struct CaznicServer {
    bridge: Arc<Bridge>,
}

impl ServerHandler for CaznicServer {
    fn get_info(&self) -> ServerConfig {
        ServerConfig::new(ServerCapabilities::builder().enable_tools().build())
            .with_server_info(Implementation::new("caznicos", env!("CARGO_PKG_VERSION")).with_title("caznic connect"))
            .with_instructions(INSTRUCTIONS)
    }

    async fn list_tools(
        &self,
        _request: Option<PaginatedRequestParams>,
        _context: RequestContext<RoleServer>,
    ) -> Result<ListToolsResult, ErrorData> {
        let tools = self.bridge.tools().await.map_err(|e| ErrorData::internal_error(e.message, None))?;
        Ok(ListToolsResult { tools: tools.iter().map(to_mcp_tool).collect(), ..Default::default() })
    }

    async fn call_tool(
        &self,
        request: CallToolRequestParams,
        context: RequestContext<RoleServer>,
    ) -> Result<CallToolResponse, ErrorData> {
        let client = context.peer.peer_info().map(|info| info.client_info.name.clone());
        let args = Value::Object(request.arguments.unwrap_or_default());
        let result = match self.bridge.call(&request.name, args, client.as_deref()).await {
            Ok(value) => CallToolResult::structured(as_object(value)),
            Err(error) => CallToolResult::structured_error(json!(error)),
        };
        Ok(result.into())
    }
}

/// Converts an announced tool to rmcp's type.
pub fn to_mcp_tool(entry: &ToolEntry) -> Tool {
    let hints = entry.annotations;
    Tool::new(entry.name.clone(), entry.description.clone(), Arc::new(entry.input_schema.clone()))
        .with_title(entry.title.clone())
        .with_annotations(
            ToolAnnotations::new()
                .read_only(hints.read_only_hint)
                .destructive(hints.destructive_hint)
                .idempotent(hints.idempotent_hint)
                .open_world(hints.open_world_hint),
        )
}

/// Structured content must be a JSON object; other results are wrapped as `{"result": …}`.
pub fn as_object(value: Value) -> Value {
    if value.is_object() { value } else { json!({ "result": value }) }
}

/// Binds the first free port from `first` on and serves MCP there in the background. Returns the bound address.
pub async fn serve(bridge: Arc<Bridge>, first: u16) -> Result<SocketAddr, String> {
    let listener = bind(first).await?;
    let addr = listener.local_addr().map_err(|e| e.to_string())?;
    let config = StreamableHttpServerConfig::default().enforce_origin_validation();
    let service = StreamableHttpService::new(
        move || Ok(CaznicServer { bridge: Arc::clone(&bridge) }),
        Arc::new(LocalSessionManager::default()),
        config,
    );
    let router = axum::Router::new().nest_service(PATH, service);
    tokio::spawn(async move {
        if let Err(error) = axum::serve(listener, router).await {
            log::error!("MCP server stopped: {error}");
        }
    });
    Ok(addr)
}

async fn bind(first: u16) -> Result<TcpListener, String> {
    for port in first..first.saturating_add(PORT_ATTEMPTS) {
        if let Ok(listener) = TcpListener::bind((Ipv4Addr::LOCALHOST, port)).await {
            return Ok(listener);
        }
    }
    Err(format!("No free port between {first} and {}", first.saturating_add(PORT_ATTEMPTS - 1)))
}

pub fn url(addr: SocketAddr) -> String {
    format!("http://{addr}{PATH}")
}

#[cfg(test)]
pub mod tests {
    use super::*;
    use crate::mcp::bridge::tests::{FakeWebview, tool};
    use reqwest::header::{ACCEPT, CONTENT_TYPE, HOST, ORIGIN};

    /// A bridge whose webview answers every call with `{"echo": <tool name>}`.
    pub fn answering_bridge() -> Arc<Bridge> {
        let webview = FakeWebview::default();
        let bridge = Arc::new(Bridge::new(Box::new(webview.clone())));
        bridge.set_tools(vec![tool("device_status"), tool("graph_get")]);
        let answering = Arc::clone(&bridge);
        tokio::spawn(async move {
            loop {
                let next = webview.calls.lock().unwrap().pop();
                match next {
                    Some(call) => {
                        answering.resolve(call.call_id, Ok(json!({ "echo": call.name })));
                    }
                    None => tokio::time::sleep(std::time::Duration::from_millis(2)).await,
                }
            }
        });
        bridge
    }

    /// Posts one JSON-RPC message and returns the first JSON-RPC message of the reply (JSON or SSE).
    async fn post(
        client: &reqwest::Client,
        url: &str,
        session: Option<&str>,
        body: Value,
    ) -> (reqwest::StatusCode, Option<String>, Value) {
        let mut request = client
            .post(url)
            .header(ACCEPT, "application/json, text/event-stream")
            .header(CONTENT_TYPE, "application/json")
            .header("MCP-Protocol-Version", "2025-06-18")
            .json(&body);
        if let Some(session) = session {
            request = request.header("Mcp-Session-Id", session);
        }
        let response = request.send().await.unwrap();
        let status = response.status();
        let session = response.headers().get("mcp-session-id").and_then(|v| v.to_str().ok()).map(str::to_owned);
        let text = response.text().await.unwrap();
        let json = text
            .lines()
            .find_map(|line| line.strip_prefix("data:").map(str::trim).filter(|d| d.starts_with('{')))
            .map(|data| serde_json::from_str(data).unwrap())
            .or_else(|| serde_json::from_str(&text).ok())
            .unwrap_or(Value::Null);
        (status, session, json)
    }

    fn initialize() -> Value {
        json!({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {
            "protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test-client", "version": "1"}}})
    }

    #[tokio::test]
    async fn serves_tools_from_the_bridge_over_http() {
        let bridge = answering_bridge();
        let addr = serve(Arc::clone(&bridge), 0).await.unwrap();
        let url = url(addr);
        let client = reqwest::Client::new();

        let (status, session, reply) = post(&client, &url, None, initialize()).await;
        assert!(status.is_success(), "{status} {reply}");
        assert_eq!(reply["result"]["serverInfo"]["name"], "caznicos");
        assert!(reply["result"]["instructions"].as_str().unwrap().contains("device_status"));
        let session = session.as_deref();
        post(&client, &url, session, json!({"jsonrpc": "2.0", "method": "notifications/initialized"})).await;

        let (_, _, listed) =
            post(&client, &url, session, json!({"jsonrpc": "2.0", "id": 2, "method": "tools/list"})).await;
        let names: Vec<&str> =
            listed["result"]["tools"].as_array().unwrap().iter().map(|t| t["name"].as_str().unwrap()).collect();
        assert_eq!(names, ["device_status", "graph_get"]);

        let call = json!({"jsonrpc": "2.0", "id": 3, "method": "tools/call", "params": {"name": "graph_get", "arguments": {}}});
        let (_, _, called) = post(&client, &url, session, call).await;
        assert_eq!(called["result"]["structuredContent"], json!({"echo": "graph_get"}));
        assert_eq!(called["result"]["isError"], false);
        assert_eq!(bridge.status().clients, 1);
    }

    #[tokio::test]
    async fn refuses_foreign_hosts_and_web_pages() {
        let addr = serve(answering_bridge(), 0).await.unwrap();
        let url = url(addr);
        let client = reqwest::Client::new();
        let rebinding = client
            .post(&url)
            .header(HOST, "evil.example")
            .header(ACCEPT, "application/json, text/event-stream")
            .json(&initialize())
            .send()
            .await
            .unwrap();
        assert_eq!(rebinding.status(), reqwest::StatusCode::FORBIDDEN);
        let page = client
            .post(&url)
            .header(ORIGIN, "https://evil.example")
            .header(ACCEPT, "application/json, text/event-stream")
            .json(&initialize())
            .send()
            .await
            .unwrap();
        assert_eq!(page.status(), reqwest::StatusCode::FORBIDDEN);
    }

    #[test]
    fn wraps_non_object_results() {
        assert_eq!(as_object(json!([1, 2])), json!({"result": [1, 2]}));
        assert_eq!(as_object(json!({"a": 1})), json!({"a": 1}));
    }

    #[test]
    fn converts_hints() {
        let mut entry = tool("configs_delete");
        entry.annotations.destructive_hint = true;
        let tool = to_mcp_tool(&entry);
        assert_eq!(tool.annotations.unwrap().destructive_hint, Some(true));
        assert_eq!(tool.title.as_deref(), Some("configs_delete"));
    }
}
