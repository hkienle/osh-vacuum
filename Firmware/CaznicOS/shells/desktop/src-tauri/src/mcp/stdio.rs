//! `caznicos mcp-stdio` (PLAN §8.3): a stdio ↔ HTTP proxy for MCP clients that can only launch local commands
//! (Claude Desktop). It reads JSON-RPC lines from stdin, posts each to the running app's MCP server and writes every
//! reply line to stdout. When the app is not running it starts it in the background, without a window, and waits for
//! the server.
//!
//! The client stays connected to the proxy while the app quits or restarts. A request that finds nobody at the
//! address, or a server that does not know the session (404), has not run: the proxy finds the app again (starting
//! it when it is closed), replays the client's handshake there for a new session and sends the request once more.
//!
//! Server-initiated messages outside a request (the optional GET stream) are not forwarded: CaznicOS sends none.

use std::process::{Command, Stdio};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use futures::future::BoxFuture;
use reqwest::StatusCode;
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

async fn proxy() -> Result<(), String> {
    let url = reach_app().await?;
    let proxy = Arc::new(Proxy::new(url, Box::new(|| Box::pin(reach_app()))));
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
        let forward = forward(Arc::clone(&proxy), message, out.clone());
        // The handshake must finish first: later requests carry the session it creates. Everything else runs
        // concurrently, so a long tool call does not hold up pings or cancellations.
        if handshake { forward.await } else { drop(tokio::spawn(forward)) }
    }

    // stdin closed: the client is gone. End the session and flush what is left.
    proxy.close().await;
    drop(out);
    let _ = writer.await;
    Ok(())
}

/// Sends one message and queues the replies. A failed request is answered with a JSON-RPC error.
async fn forward(proxy: Arc<Proxy>, message: Value, out: mpsc::UnboundedSender<String>) {
    match proxy.send(&message).await {
        Ok(replies) => replies.into_iter().for_each(|reply| drop(out.send(reply))),
        Err(error) => {
            if let Some(id) = message.get("id") {
                let reply = json!({ "jsonrpc": "2.0", "id": id, "error": { "code": -32603, "message": error } });
                let _ = out.send(reply.to_string());
            }
        }
    }
}

/// Finds the running app's server and returns its URL, starting the app when needed (`reach_app`; tests use their
/// own).
type Reach = Box<dyn Fn() -> BoxFuture<'static, Result<String, String>> + Send + Sync>;

/// Where requests go: the app's server and the MCP session the proxy holds there.
#[derive(Debug, Clone, Default)]
struct Session {
    url: String,
    id: Option<String>,
    protocol: Option<String>,
    /// Counts reconnections, so that requests which failed on the same session reconnect once.
    generation: u64,
}

/// What the server answered: its JSON-RPC messages and the session id header, if it sent one.
struct Reply {
    messages: Vec<String>,
    session: Option<String>,
}

/// A post without an answer.
enum Failure {
    /// Nobody listens at the address, or the server does not know the session: the app quit or restarted and the
    /// request did not run, so it may be sent again.
    Gone(String),
    /// Anything else, including a connection lost during a request: that request may have run and is not repeated.
    Failed(String),
}

impl Failure {
    fn message(self) -> String {
        match self {
            Self::Gone(message) | Self::Failed(message) => message,
        }
    }
}

struct Proxy {
    http: reqwest::Client,
    reach: Reach,
    /// Held while reconnecting, so that no request goes out with a half-made session.
    session: tokio::sync::Mutex<Session>,
    /// The client's `initialize` and `notifications/initialized`, replayed to a restarted app.
    handshake: Mutex<Vec<Value>>,
}

impl Proxy {
    fn new(url: String, reach: Reach) -> Self {
        Self {
            http: reqwest::Client::new(),
            reach,
            session: tokio::sync::Mutex::new(Session { url, ..Session::default() }),
            handshake: Mutex::default(),
        }
    }

    /// Sends one message. When the app is gone or no longer knows the session, reconnects and sends it once more.
    async fn send(&self, message: &Value) -> Result<Vec<String>, String> {
        let mut session = self.session.lock().await.clone();
        let mut result = self.post(&session, message).await;
        if let Err(Failure::Gone(_)) = result {
            session = self.reconnect(session.generation).await?;
            result = self.post(&session, message).await;
        }
        let reply = result.map_err(Failure::message)?;
        self.learn(message, &reply, session.generation).await;
        Ok(reply.messages)
    }

    /// Keeps what later requests need: the session id, the negotiated protocol version and the handshake. A reply
    /// from before a reconnection does not change the session.
    async fn learn(&self, message: &Value, reply: &Reply, generation: u64) {
        let protocol = protocol_of(message, &reply.messages);
        if reply.session.is_some() || protocol.is_some() {
            let mut session = self.session.lock().await;
            if session.generation != generation {
                return;
            }
            if let Some(id) = &reply.session {
                session.id = Some(id.clone());
            }
            if protocol.is_some() {
                session.protocol = protocol;
            }
        }
        let mut handshake = self.handshake.lock().expect("handshake lock");
        match message.get("method").and_then(Value::as_str) {
            Some("initialize") => *handshake = vec![message.clone()],
            Some("notifications/initialized") if handshake.len() == 1 => handshake.push(message.clone()),
            _ => {}
        }
    }

    /// Finds the app again (starting it when it is closed), replays the client's handshake there and keeps the new
    /// session. Requests that failed on the same session wait for this one reconnection and then use it.
    async fn reconnect(&self, failed: u64) -> Result<Session, String> {
        let mut current = self.session.lock().await;
        if current.generation != failed {
            return Ok(current.clone());
        }
        let mut fresh = Session { url: (self.reach)().await?, generation: failed + 1, ..Session::default() };
        let handshake = self.handshake.lock().expect("handshake lock").clone();
        for message in &handshake {
            // The client has its answer to the handshake already; only the new session counts.
            let reply = self.post(&fresh, message).await.map_err(Failure::message)?;
            if let Some(id) = reply.session {
                fresh.id = Some(id);
            }
            if let Some(protocol) = protocol_of(message, &reply.messages) {
                fresh.protocol = Some(protocol);
            }
        }
        *current = fresh.clone();
        Ok(fresh)
    }

    async fn post(&self, session: &Session, message: &Value) -> Result<Reply, Failure> {
        let mut request = self
            .http
            .post(&session.url)
            .header(ACCEPT, "application/json, text/event-stream")
            .header(CONTENT_TYPE, "application/json")
            .body(message.to_string());
        if let Some(id) = &session.id {
            request = request.header(SESSION_HEADER, id);
        }
        if let Some(version) = &session.protocol {
            request = request.header(PROTOCOL_HEADER, version);
        }
        let response = request.send().await.map_err(|e| {
            let message = format!("caznic connect is not reachable: {e}");
            if e.is_connect() { Failure::Gone(message) } else { Failure::Failed(message) }
        })?;
        let id = response.headers().get(SESSION_HEADER).and_then(|v| v.to_str().ok()).map(str::to_owned);
        let status = response.status();
        let is_stream = response
            .headers()
            .get(CONTENT_TYPE)
            .and_then(|v| v.to_str().ok())
            .is_some_and(|v| v.starts_with("text/event-stream"));
        let body =
            response.text().await.map_err(|e| Failure::Failed(format!("caznic connect stopped answering: {e}")))?;
        if status == StatusCode::NOT_FOUND && session.id.is_some() {
            return Err(Failure::Gone(format!("caznic connect no longer knows this session ({status})")));
        }
        if !status.is_success() {
            return Err(Failure::Failed(format!("caznic connect refused the request ({status}): {}", body.trim())));
        }
        Ok(Reply { messages: if is_stream { sse_data(&body) } else { non_empty(body) }, session: id })
    }

    /// Ends the session, if the app is still there.
    async fn close(&self) {
        let session = self.session.lock().await.clone();
        if let Some(id) = session.id {
            let _ = self.http.delete(&session.url).header(SESSION_HEADER, id).send().await;
        }
    }
}

/// The protocol version an `initialize` reply negotiated; later requests must name it.
fn protocol_of(message: &Value, replies: &[String]) -> Option<String> {
    if message.get("method").and_then(Value::as_str) != Some("initialize") {
        return None;
    }
    replies
        .iter()
        .filter_map(|reply| serde_json::from_str::<Value>(reply).ok())
        .find_map(|reply| reply["result"]["protocolVersion"].as_str().map(str::to_owned))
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

/// The URL of the running app's server; starts the app when it does not answer. Reads the address again every time,
/// because a restarted app may listen on another port.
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
    Err("caznic connect did not start. Open caznic connect, then try again.".into())
}

async fn running_app() -> Option<String> {
    let endpoint = endpoint::read()?;
    let reachable = tokio::time::timeout(POLL, tokio::net::TcpStream::connect(("127.0.0.1", endpoint.port))).await;
    matches!(reachable, Ok(Ok(_))).then_some(endpoint.url)
}

/// Starts the app (this binary) in the background, without its window, detached from the client's stdio. A new AI
/// session must not open a window; the person opens the app when they want to see it.
fn launch_app() -> Result<(), String> {
    let exe = std::env::current_exe().map_err(|e| e.to_string())?;
    Command::new(exe)
        .arg(crate::BACKGROUND_ARG)
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .spawn()
        .map(drop)
        .map_err(|e| format!("Could not start caznic connect: {e}"))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::mcp::server::{self, tests::answering_bridge};
    use std::sync::atomic::{AtomicUsize, Ordering};

    #[test]
    fn reads_messages_from_an_event_stream() {
        let body = "id: 0\nretry: 3000\ndata:\n\n: keep-alive\n\nevent: message\ndata: {\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}\n\ndata: {\"a\":\ndata: 1}\n\n";
        assert_eq!(sse_data(body), ["{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}", "{\"a\":\n1}"]);
    }

    #[test]
    fn keeps_the_negotiated_protocol_version() {
        let initialize = json!({"jsonrpc": "2.0", "id": 1, "method": "initialize"});
        let reply = [r#"{"jsonrpc":"2.0","id":1,"result":{"protocolVersion":"2025-06-18"}}"#.to_owned()];
        assert_eq!(protocol_of(&initialize, &reply).as_deref(), Some("2025-06-18"));
        let other = json!({"jsonrpc": "2.0", "id": 2, "method": "tools/list"});
        assert_eq!(protocol_of(&other, &[r#"{"result":{"protocolVersion":"1999"}}"#.into()]), None);
    }

    fn initialize() -> Value {
        json!({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {
            "protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "claude-ai", "version": "1"}}})
    }

    fn call(id: u64) -> Value {
        json!({"jsonrpc": "2.0", "id": id, "method": "tools/call", "params": {"name": "graph_get", "arguments": {}}})
    }

    async fn app() -> String {
        server::url(server::serve(answering_bridge(), 0).await.unwrap())
    }

    /// A proxy whose `reach_app` finds `restarted`, counting how often it was asked.
    fn proxy_finding(first: &str, restarted: &str) -> (Proxy, Arc<AtomicUsize>) {
        let reached = Arc::new(AtomicUsize::new(0));
        let (count, url) = (Arc::clone(&reached), restarted.to_owned());
        let reach: Reach = Box::new(move || {
            count.fetch_add(1, Ordering::SeqCst);
            let url = url.clone();
            Box::pin(async move { Ok(url) })
        });
        (Proxy::new(first.to_owned(), reach), reached)
    }

    /// Runs the client's handshake through the proxy and returns the session id it got.
    async fn handshake(proxy: &Proxy) -> String {
        let replies = proxy.send(&initialize()).await.unwrap();
        assert!(replies[0].contains("\"serverInfo\""), "{replies:?}");
        assert!(
            proxy.send(&json!({"jsonrpc": "2.0", "method": "notifications/initialized"})).await.unwrap().is_empty()
        );
        proxy.session.lock().await.id.clone().unwrap()
    }

    fn echoed(replies: &[String], id: u64) -> bool {
        let reply: Value = serde_json::from_str(&replies[0]).unwrap();
        reply["id"] == id && reply["result"]["structuredContent"] == json!({"echo": "graph_get"})
    }

    #[tokio::test]
    async fn a_restarted_app_gets_the_handshake_again_and_the_call_once_more() {
        let (first, second) = (app().await, app().await);
        let (proxy, reached) = proxy_finding(&first, &second);
        let old = handshake(&proxy).await;
        assert!(echoed(&proxy.send(&call(2)).await.unwrap(), 2));

        // The app restarted: its address now answers with a server that never saw the session (404).
        proxy.session.lock().await.url = second.clone();
        let replies = proxy.send(&call(3)).await.unwrap();
        assert!(echoed(&replies, 3), "{replies:?}");
        let session = proxy.session.lock().await.clone();
        assert_ne!(session.id.as_deref(), Some(old.as_str()), "a new session");
        assert_eq!(session.protocol.as_deref(), Some("2025-06-18"));
        assert_eq!(reached.load(Ordering::SeqCst), 1);
        assert!(echoed(&proxy.send(&call(4)).await.unwrap(), 4), "later calls use the new session");
        assert_eq!(reached.load(Ordering::SeqCst), 1);
    }

    #[tokio::test]
    async fn a_closed_app_is_found_again_on_its_new_port() {
        let (first, reopened) = (app().await, app().await);
        let (proxy, reached) = proxy_finding(&first, &reopened);
        handshake(&proxy).await;

        // The user quit the app: nobody listens at the old address any more.
        let closed = std::net::TcpListener::bind("127.0.0.1:0").unwrap().local_addr().unwrap();
        proxy.session.lock().await.url = server::url(closed);
        let replies = proxy.send(&call(5)).await.unwrap();
        assert!(echoed(&replies, 5), "{replies:?}");
        assert_eq!(proxy.session.lock().await.url, reopened);
        assert_eq!(reached.load(Ordering::SeqCst), 1);
    }

    #[tokio::test]
    async fn requests_that_fail_together_reconnect_once() {
        let (first, second) = (app().await, app().await);
        let (proxy, reached) = proxy_finding(&first, &second);
        handshake(&proxy).await;
        proxy.session.lock().await.url = second.clone();
        let (six, seven) = (call(6), call(7));
        let (a, b) = tokio::join!(proxy.send(&six), proxy.send(&seven));
        assert!(echoed(&a.unwrap(), 6));
        assert!(echoed(&b.unwrap(), 7));
        assert_eq!(reached.load(Ordering::SeqCst), 1);
    }

    #[tokio::test]
    async fn says_so_when_the_app_cannot_be_started() {
        let closed = std::net::TcpListener::bind("127.0.0.1:0").unwrap().local_addr().unwrap();
        let reach: Reach = Box::new(|| Box::pin(async { Err("caznic connect did not start.".to_owned()) }));
        let proxy = Proxy::new(server::url(closed), reach);
        assert_eq!(proxy.send(&initialize()).await.unwrap_err(), "caznic connect did not start.");
    }
}
