//! `caznicos mcp-stdio` (PLAN §8.3): a stdio ↔ HTTP proxy for MCP clients that can only launch local commands
//! (Claude Desktop). It reads JSON-RPC lines from stdin, posts each to the running app's MCP server and writes every
//! reply line to stdout. When the app is not running it starts it and waits for the server.
//!
//! Server-initiated messages outside a request (the optional GET stream) are not forwarded: CaznicOS sends none.

use std::process::{Command, Stdio};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use reqwest::header::{ACCEPT, CONTENT_TYPE};
use serde_json::{Value, json};
use tokio::io::{AsyncBufReadExt, AsyncWriteExt, BufReader};
use tokio::sync::mpsc;

use super::endpoint;

const LAUNCH_WAIT: Duration = Duration::from_secs(20);
const POLL: Duration = Duration::from_millis(250);
const SESSION_HEADER: &str = "mcp-session-id";
const PROTOCOL_HEADER: &str = "mcp-protocol-version";

/// Runs the proxy until stdin closes. Returns the process exit code.
pub fn run() -> i32 {
    let runtime = match tokio::runtime::Builder::new_current_thread().enable_all().build() {
        Ok(runtime) => runtime,
        Err(error) => {
            eprintln!("caznicos mcp-stdio: {error}");
            return 1;
        }
    };
    match runtime.block_on(proxy()) {
        Ok(()) => 0,
        Err(message) => {
            eprintln!("caznicos mcp-stdio: {message}");
            1
        }
    }
}

/// The MCP session as negotiated through the proxy.
#[derive(Default)]
struct Session {
    id: Mutex<Option<String>>,
    protocol: Mutex<Option<String>>,
}

async fn proxy() -> Result<(), String> {
    let url = reach_app().await?;
    let http = reqwest::Client::new();
    let session = Arc::new(Session::default());
    let (out, mut lines_out) = mpsc::unbounded_channel::<String>();
    let writer = tokio::spawn(async move {
        let mut stdout = tokio::io::stdout();
        while let Some(line) = lines_out.recv().await {
            let written = stdout.write_all(format!("{line}\n").as_bytes()).await.and(stdout.flush().await);
            if written.is_err() {
                return;
            }
        }
    });

    let mut lines = BufReader::new(tokio::io::stdin()).lines();
    while let Some(line) = lines.next_line().await.map_err(|e| e.to_string())? {
        let Ok(message) = serde_json::from_str::<Value>(&line) else {
            continue;
        };
        let handshake = message.get("method").and_then(Value::as_str) == Some("initialize");
        let forward = forward(http.clone(), url.clone(), Arc::clone(&session), message, out.clone());
        // The handshake must finish first: later requests carry the session it creates. Everything else runs
        // concurrently, so a long tool call does not hold up pings or cancellations.
        if handshake { forward.await } else { drop(tokio::spawn(forward)) }
    }

    // stdin closed: the client is gone. End the session and flush what is left.
    let id = session.id.lock().expect("session lock").clone();
    if let Some(id) = id {
        let _ = http.delete(&url).header(SESSION_HEADER, id).send().await;
    }
    drop(out);
    let _ = writer.await;
    Ok(())
}

/// Posts one message and queues the replies. A failed request is answered with a JSON-RPC error.
async fn forward(
    http: reqwest::Client,
    url: String,
    session: Arc<Session>,
    message: Value,
    out: mpsc::UnboundedSender<String>,
) {
    match post(&http, &url, &session, &message).await {
        Ok(replies) => replies.into_iter().for_each(|reply| drop(out.send(reply))),
        Err(error) => {
            if let Some(id) = message.get("id") {
                let reply = json!({ "jsonrpc": "2.0", "id": id, "error": { "code": -32603, "message": error } });
                let _ = out.send(reply.to_string());
            }
        }
    }
}

async fn post(http: &reqwest::Client, url: &str, session: &Session, message: &Value) -> Result<Vec<String>, String> {
    let mut request = http
        .post(url)
        .header(ACCEPT, "application/json, text/event-stream")
        .header(CONTENT_TYPE, "application/json")
        .body(message.to_string());
    if let Some(id) = session.id.lock().expect("session lock").clone() {
        request = request.header(SESSION_HEADER, id);
    }
    if let Some(version) = session.protocol.lock().expect("session lock").clone() {
        request = request.header(PROTOCOL_HEADER, version);
    }
    let response = request.send().await.map_err(|e| format!("CaznicOS is not reachable: {e}"))?;
    if let Some(id) = response.headers().get(SESSION_HEADER).and_then(|v| v.to_str().ok()) {
        *session.id.lock().expect("session lock") = Some(id.to_owned());
    }
    let status = response.status();
    let is_stream = response
        .headers()
        .get(CONTENT_TYPE)
        .and_then(|v| v.to_str().ok())
        .is_some_and(|v| v.starts_with("text/event-stream"));
    let body = response.text().await.map_err(|e| format!("CaznicOS stopped answering: {e}"))?;
    if !status.is_success() {
        return Err(format!("CaznicOS refused the request ({status}): {}", body.trim()));
    }
    let replies = if is_stream { sse_data(&body) } else { non_empty(body) };
    remember_protocol(session, message, &replies);
    Ok(replies)
}

/// After the handshake, later requests must name the negotiated protocol version.
fn remember_protocol(session: &Session, message: &Value, replies: &[String]) {
    if message.get("method").and_then(Value::as_str) != Some("initialize") {
        return;
    }
    let version = replies
        .iter()
        .filter_map(|reply| serde_json::from_str::<Value>(reply).ok())
        .find_map(|reply| reply["result"]["protocolVersion"].as_str().map(str::to_owned));
    if let Some(version) = version {
        *session.protocol.lock().expect("session lock") = Some(version);
    }
}

/// The JSON-RPC messages in a server-sent-events body: one per event, multi-line data joined, empty events skipped.
pub fn sse_data(body: &str) -> Vec<String> {
    body.replace("\r\n", "\n")
        .split("\n\n")
        .map(|event| {
            event
                .lines()
                .filter_map(|line| line.strip_prefix("data:"))
                .map(|data| data.strip_prefix(' ').unwrap_or(data))
                .collect::<Vec<_>>()
                .join("\n")
        })
        .filter(|data| !data.trim().is_empty())
        .collect()
}

fn non_empty(body: String) -> Vec<String> {
    let body = body.trim();
    if body.is_empty() { Vec::new() } else { vec![body.to_owned()] }
}

/// The URL of the running app's server; starts the app when it does not answer.
async fn reach_app() -> Result<String, String> {
    if let Some(url) = running_app().await {
        return Ok(url);
    }
    launch_app()?;
    let deadline = Instant::now() + LAUNCH_WAIT;
    while Instant::now() < deadline {
        tokio::time::sleep(POLL).await;
        if let Some(url) = running_app().await {
            return Ok(url);
        }
    }
    Err("CaznicOS did not start. Open the CaznicOS app, then try again.".into())
}

async fn running_app() -> Option<String> {
    let endpoint = endpoint::read()?;
    let reachable = tokio::time::timeout(POLL, tokio::net::TcpStream::connect(("127.0.0.1", endpoint.port))).await;
    matches!(reachable, Ok(Ok(_))).then_some(endpoint.url)
}

/// Starts the app (this binary without arguments), detached from the client's stdio.
fn launch_app() -> Result<(), String> {
    let exe = std::env::current_exe().map_err(|e| e.to_string())?;
    Command::new(exe)
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .spawn()
        .map(drop)
        .map_err(|e| format!("Could not start CaznicOS: {e}"))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_messages_from_an_event_stream() {
        let body = "id: 0\nretry: 3000\ndata:\n\n: keep-alive\n\nevent: message\ndata: {\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}\n\ndata: {\"a\":\ndata: 1}\n\n";
        assert_eq!(sse_data(body), ["{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}", "{\"a\":\n1}"]);
    }

    #[test]
    fn keeps_the_negotiated_protocol_version() {
        let session = Session::default();
        let initialize = json!({"jsonrpc": "2.0", "id": 1, "method": "initialize"});
        remember_protocol(
            &session,
            &initialize,
            &[r#"{"jsonrpc":"2.0","id":1,"result":{"protocolVersion":"2025-06-18"}}"#.into()],
        );
        assert_eq!(session.protocol.lock().unwrap().as_deref(), Some("2025-06-18"));
        let other = json!({"jsonrpc": "2.0", "id": 2, "method": "tools/list"});
        remember_protocol(&session, &other, &[r#"{"result":{"protocolVersion":"1999"}}"#.into()]);
        assert_eq!(session.protocol.lock().unwrap().as_deref(), Some("2025-06-18"));
    }
}
