//! Connecting MCP clients to CaznicOS (PLAN §8.5): one row per known client with a snippet to copy and, where the
//! client has an official way to add a server, a Connect button.
//!
//! Every client gets the same stdio entry: this app's binary with `mcp-stdio` (`stdio.rs`), which finds the running
//! app's server on whatever port it got and starts the app when it is closed. No address and no secret goes into a
//! link or a command. Each route says where it was checked; last review `VERIFIED_ON`.
//! - Claude Desktop: a Claude extension (`.mcpb`, manifest 0.3, server type `binary`) that Claude opens with its own
//!   install dialog (`claude.rs`).
//! - Claude Code, Codex, Gemini CLI: their own `mcp remove` and `mcp add` (`cli.rs`; code.claude.com/docs/en/mcp,
//!   developers.openai.com/codex/mcp, geminicli.com/docs/tools/mcp-server).
//! - Cursor: `cursor://anysphere.cursor-deeplink/mcp/install?name=…&config=<base64 JSON>` (Cursor's install links).
//! - VS Code: `vscode:mcp/install?<JSON>` (VS Code's MCP docs, "install links").
//! - LM Studio: `lmstudio://add_mcp?name=…&config=<base64 JSON>` (lmstudio.ai/docs/app/mcp/deeplink).
//! - Goose: its install links only start npx, uvx, jbang, goosed or docker (block.github.io/goose, "Using
//!   Extensions"), so it gets a config snippet, as Windsurf and OpenCode, which have no install link.

use std::path::{Path, PathBuf};

use base64::Engine as _;
use base64::engine::general_purpose::STANDARD as BASE64;
use serde::Serialize;
use serde_json::{Value, json};

use super::STDIO_COMMAND;
use super::entries::State;

pub const VERIFIED_ON: &str = "2026-12-04";
/// The entry's name in every client, and the extension's name in Claude.
pub const SERVER_NAME: &str = "caznicos";

/// What every client starts: this app's binary as the stdio proxy, under one entry name.
#[derive(Debug, Clone, PartialEq)]
pub struct Launch {
    /// `caznicos`, or `caznicos-dev` for a debug build, so a build from the source tree never replaces the app's
    /// entry (a client keeps one entry per name).
    pub name: String,
    pub exe: PathBuf,
}

impl Launch {
    pub fn current() -> Result<Self, String> {
        let exe = std::env::current_exe().map_err(|e| e.to_string())?;
        Ok(Self { name: entry_name(cfg!(debug_assertions)).into(), exe })
    }

    pub fn command(&self) -> String {
        self.exe.to_string_lossy().into_owned()
    }

    pub fn args(&self) -> Vec<String> {
        vec![STDIO_COMMAND.into()]
    }

    /// The entry as most clients write it (`mcpServers` in Cursor, Claude Desktop, LM Studio, Windsurf).
    pub fn entry(&self) -> Value {
        json!({ "command": self.command(), "args": self.args() })
    }

    pub fn is_dev(&self) -> bool {
        self.name != SERVER_NAME
    }
}

pub fn entry_name(dev: bool) -> &'static str {
    if dev { "caznicos-dev" } else { SERVER_NAME }
}

/// Every client starts the app by its path, so it must not run from a place that goes away: a disk image (read-only)
/// or macOS's quarantine copy (App Translocation).
pub fn check_installed(exe: &Path) -> Result<(), String> {
    if exe.to_string_lossy().contains("/AppTranslocation/") || on_read_only_volume(exe) {
        return Err("caznic connect runs from a temporary place (the disk image or a quarantine copy). Move it to \
                    Applications, open it from there and connect again."
            .into());
    }
    Ok(())
}

#[cfg(unix)]
fn on_read_only_volume(path: &Path) -> bool {
    use std::os::unix::ffi::OsStrExt;
    let Ok(path) = std::ffi::CString::new(path.as_os_str().as_bytes()) else { return false };
    // SAFETY: statvfs only writes into the zeroed struct we pass; the path is a valid C string.
    let mut stat: libc::statvfs = unsafe { std::mem::zeroed() };
    let found = unsafe { libc::statvfs(path.as_ptr(), &mut stat) } == 0;
    found && stat.f_flag & libc::ST_RDONLY != 0
}

#[cfg(not(unix))]
fn on_read_only_volume(_path: &Path) -> bool {
    false
}

/// One row of the AI access panel (`McpClientSetup` in app/src/platform.ts).
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct ClientSetup {
    pub id: &'static str,
    pub name: &'static str,
    pub snippet: String,
    /// How Connect works: "extension" (Claude's install dialog), "link" (the client asks) or "cli" (its own command).
    #[serde(skip_serializing_if = "Option::is_none")]
    pub install: Option<&'static str>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub note: Option<String>,
    /// What the client already has under our entry name.
    #[serde(skip_serializing_if = "Option::is_none")]
    pub state: Option<State>,
}

/// What Connect does for a client.
#[derive(Debug, Clone, PartialEq)]
pub enum Install {
    /// Opens an install link; the client asks the user to confirm.
    Link(String),
    /// Writes a Claude extension and opens it with Claude, which shows its install dialog.
    ClaudeExtension,
    /// Runs the client's own command-line tool (`tool`): `mcp remove` for an entry it has, then `mcp add`.
    Cli { tool: &'static str },
}

/// The client's name for messages.
pub fn label(client: &str) -> &'static str {
    match client {
        "claude-desktop" => "Claude",
        "claude-code" => "Claude Code",
        "codex" => "Codex",
        "gemini" => "Gemini CLI",
        "cursor" => "Cursor",
        "vscode" => "VS Code",
        "lmstudio" => "LM Studio",
        "goose" => "Goose",
        "windsurf" => "Windsurf",
        "opencode" => "OpenCode",
        _ => "the client",
    }
}

/// The rows for every known client, with what each already has (`state`, from `entries::state`).
pub fn clients(launch: &Launch, state: impl Fn(&str) -> Option<State>) -> Vec<ClientSetup> {
    let row = |id: &'static str, snippet: String, install: Option<&'static str>, note: String| ClientSetup {
        id,
        name: label(id),
        snippet,
        install,
        note: Some(note),
        state: state(id),
    };
    let cli = |id: &'static str| {
        let tool = tool(id).unwrap_or_default();
        let mut lines = Vec::new();
        if state(id).is_some() {
            lines.push(shell_line(tool, &remove_args(id, &launch.name)));
        }
        lines.push(shell_line(tool, &add_args(id, launch)));
        lines.join("\n")
    };
    let mut rows = Vec::new();
    if cfg!(any(target_os = "macos", target_os = "windows")) {
        rows.push(row(
            "claude-desktop",
            pretty(&json!({ "mcpServers": { launch.name.clone(): launch.entry() } })),
            Some("extension"),
            "Opens Claude, which asks you to install the caznic connect extension.".into(),
        ));
    }
    rows.extend([
        row(
            "claude-code",
            cli("claude-code"),
            Some("cli"),
            "Adds caznic connect for every project with Claude Code's own command.".into(),
        ),
        row("codex", cli("codex"), Some("cli"), "Adds caznic connect with Codex's own command.".into()),
        row("gemini", cli("gemini"), Some("cli"), "Adds caznic connect for every project with Gemini CLI's own command.".into()),
        row("cursor", pretty(&json!({ "mcpServers": { launch.name.clone(): launch.entry() } })), Some("link"), "Opens Cursor, which asks you to add caznic connect.".into()),
        row(
            "vscode",
            shell_line("code", &["--add-mcp".into(), vscode_entry(launch).to_string()]),
            Some("link"),
            "Opens VS Code, which asks you to install caznic connect.".into(),
        ),
        row("lmstudio", pretty(&json!({ "mcpServers": { launch.name.clone(): launch.entry() } })), Some("link"), "Opens LM Studio, which asks you to add caznic connect.".into()),
        row(
            "goose",
            goose_yaml(launch),
            None,
            "Add under extensions: in ~/.config/goose/config.yaml (Goose's install links only start npx, uvx or docker)."
                .into(),
        ),
        row(
            "windsurf",
            pretty(&json!({ "mcpServers": { launch.name.clone(): launch.entry() } })),
            None,
            "Add to ~/.codeium/windsurf/mcp_config.json, or in Windsurf under MCP servers → View raw config.".into(),
        ),
        row(
            "opencode",
            pretty(&json!({ "mcp": { "servers": { launch.name.clone(): opencode_entry(launch) } } })),
            None,
            "Add to opencode.json (~/.config/opencode/ for every project). OpenCode 1.x: put the entry directly under mcp."
                .into(),
        ),
    ]);
    rows
}

/// What Connect does for `client`, or None when it only offers a snippet.
pub fn install_for(client: &str, launch: &Launch) -> Option<Install> {
    match client {
        "claude-desktop" => Some(Install::ClaudeExtension),
        "cursor" => Some(Install::Link(cursor_link(launch))),
        "vscode" => Some(Install::Link(vscode_link(launch))),
        "lmstudio" => Some(Install::Link(lmstudio_link(launch))),
        _ => tool(client).map(|tool| Install::Cli { tool }),
    }
}

/* ------------------------------------------------------------------ Install links */

/// Percent-encodes everything but the unreserved characters (RFC 3986), for a value inside an install link.
fn encode(text: &str) -> String {
    text.bytes()
        .map(|b| match b {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'-' | b'.' | b'_' | b'~' => (b as char).to_string(),
            _ => format!("%{b:02X}"),
        })
        .collect()
}

/// Cursor's install link: the entry's name and its `mcp.json` entry as base64 JSON.
pub fn cursor_link(launch: &Launch) -> String {
    let config = BASE64.encode(launch.entry().to_string());
    format!("cursor://anysphere.cursor-deeplink/mcp/install?name={}&config={}", encode(&launch.name), encode(&config))
}

/// LM Studio's install link, built like Cursor's (it follows Cursor's `mcp.json` notation).
pub fn lmstudio_link(launch: &Launch) -> String {
    let config = BASE64.encode(launch.entry().to_string());
    format!("lmstudio://add_mcp?name={}&config={}", encode(&launch.name), encode(&config))
}

/// VS Code's install link: the whole server entry as URL-encoded JSON.
pub fn vscode_link(launch: &Launch) -> String {
    format!("vscode:mcp/install?{}", encode(&vscode_entry(launch).to_string()))
}

fn vscode_entry(launch: &Launch) -> Value {
    json!({ "name": launch.name, "type": "stdio", "command": launch.command(), "args": launch.args() })
}

fn opencode_entry(launch: &Launch) -> Value {
    let mut command = vec![launch.command()];
    command.extend(launch.args());
    json!({ "type": "local", "command": command })
}

fn goose_yaml(launch: &Launch) -> String {
    let display = if launch.is_dev() { "caznic connect (dev)" } else { "caznic connect" };
    format!(
        "extensions:\n  {name}:\n    name: {display}\n    type: stdio\n    cmd: {cmd}\n    args: [{args}]\n    enabled: true\n    timeout: 300\n",
        name = launch.name,
        cmd = json!(launch.command()),
        args = launch.args().join(", "),
    )
}

/* ------------------------------------------------------------------ Command-line clients */

/// The command-line tool of `client`, as a terminal knows it.
pub fn tool(client: &str) -> Option<&'static str> {
    match client {
        "claude-code" => Some("claude"),
        "codex" => Some("codex"),
        "gemini" => Some("gemini"),
        _ => None,
    }
}

/// The client's own `mcp remove` for the entry `name`, at the scope `add_args` writes.
pub fn remove_args(client: &str, name: &str) -> Vec<String> {
    let words: &[&str] = if client == "codex" { &["mcp", "remove"] } else { &["mcp", "remove", "--scope", "user"] };
    words.iter().map(|w| w.to_string()).chain([name.to_owned()]).collect()
}

/// The client's own `mcp add` for our stdio entry. Claude Code and Codex take the command after `--`; Gemini CLI
/// takes it as a word of its own, followed by its arguments (`gemini mcp add [options] <name> <command> [args...]`).
pub fn add_args(client: &str, launch: &Launch) -> Vec<String> {
    let words: &[&str] = match client {
        "claude-code" => &["mcp", "add", "--scope", "user"],
        "gemini" => &["mcp", "add", "--scope", "user"],
        _ => &["mcp", "add"],
    };
    let mut args: Vec<String> = words.iter().map(|w| w.to_string()).collect();
    args.push(launch.name.clone());
    if client != "gemini" {
        args.push("--".into());
    }
    args.push(launch.command());
    args.extend(launch.args());
    args
}

/// A command line for a terminal: words with anything a shell would read quoted.
fn shell_line(tool: &str, args: &[String]) -> String {
    std::iter::once(tool.to_owned()).chain(args.iter().map(|a| quote(a))).collect::<Vec<_>>().join(" ")
}

fn quote(word: &str) -> String {
    let plain = !word.is_empty()
        && word
            .chars()
            .all(|c| c.is_ascii_alphanumeric() || matches!(c, '-' | '_' | '.' | '/' | ':' | '=' | '@' | '+'));
    if plain {
        word.into()
    } else if cfg!(windows) {
        format!("\"{}\"", word.replace('"', "\\\""))
    } else {
        format!("'{}'", word.replace('\'', r"'\''"))
    }
}

fn pretty(value: &Value) -> String {
    serde_json::to_string_pretty(value).expect("JSON values always serialise")
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;

    pub(crate) fn launch() -> Launch {
        Launch {
            name: SERVER_NAME.into(),
            exe: PathBuf::from("/Applications/caznic connect.app/Contents/MacOS/caznicos"),
        }
    }

    pub(crate) fn percent_decode(text: &str) -> String {
        let bytes = text.as_bytes();
        let mut out = Vec::new();
        let mut i = 0;
        while i < bytes.len() {
            if bytes[i] == b'%' {
                out.push(u8::from_str_radix(&text[i + 1..i + 3], 16).unwrap());
                i += 3;
            } else {
                out.push(bytes[i]);
                i += 1;
            }
        }
        String::from_utf8(out).unwrap()
    }

    #[test]
    fn every_snippet_starts_the_app_binary_as_the_stdio_proxy() {
        let launch = launch();
        for client in clients(&launch, |_| None) {
            assert!(client.snippet.contains(SERVER_NAME), "{}", client.id);
            assert!(
                client.snippet.contains("/Applications/caznic connect.app/Contents/MacOS/caznicos"),
                "{}",
                client.id
            );
            assert!(client.snippet.contains(STDIO_COMMAND), "{}", client.id);
            assert!(!client.snippet.contains("http"), "{} carries no address", client.id);
        }
    }

    #[test]
    fn only_clients_with_an_official_route_offer_connect() {
        let launch = launch();
        for client in clients(&launch, |_| None) {
            assert_eq!(client.install.is_some(), install_for(client.id, &launch).is_some(), "{}", client.id);
        }
        assert_eq!(install_for("goose", &launch), None);
        assert_eq!(install_for("codex", &launch), Some(Install::Cli { tool: "codex" }));
    }

    #[test]
    fn install_links_carry_the_stdio_entry() {
        let launch = launch();
        let entry =
            json!({ "command": "/Applications/caznic connect.app/Contents/MacOS/caznicos", "args": ["mcp-stdio"] });
        let cursor = cursor_link(&launch);
        assert!(cursor.starts_with("cursor://anysphere.cursor-deeplink/mcp/install?name=caznicos&config="));
        let config = cursor.split("config=").nth(1).unwrap();
        // Base64's + / = are percent-encoded, so the link survives any URL parser.
        assert!(!config.contains(['+', '/', '=']));
        let decoded: Value = serde_json::from_slice(&BASE64.decode(percent_decode(config)).unwrap()).unwrap();
        assert_eq!(decoded, entry);

        let lmstudio = lmstudio_link(&launch);
        assert!(lmstudio.starts_with("lmstudio://add_mcp?name=caznicos&config="));
        assert_eq!(lmstudio.split_once("&config=").unwrap().1, config);

        let vscode = vscode_link(&launch);
        let decoded: Value =
            serde_json::from_str(&percent_decode(vscode.strip_prefix("vscode:mcp/install?").unwrap())).unwrap();
        assert_eq!(
            decoded,
            json!({ "name": "caznicos", "type": "stdio", "command": entry["command"], "args": ["mcp-stdio"] })
        );
    }

    #[test]
    fn a_debug_build_has_an_entry_of_its_own() {
        let dev = Launch { name: entry_name(true).into(), ..launch() };
        assert!(cursor_link(&dev).contains("?name=caznicos-dev&"));
        assert!(add_args("codex", &dev).contains(&"caznicos-dev".to_owned()));
        assert!(goose_yaml(&dev).contains("caznic connect (dev)"));
    }

    #[test]
    fn command_line_clients_use_their_own_add_and_remove() {
        let launch = launch();
        let exe = launch.command();
        let words = |client: &str| add_args(client, &launch);
        assert_eq!(words("claude-code"), ["mcp", "add", "--scope", "user", "caznicos", "--", &exe, "mcp-stdio"]);
        assert_eq!(words("codex"), ["mcp", "add", "caznicos", "--", &exe, "mcp-stdio"]);
        assert_eq!(words("gemini"), ["mcp", "add", "--scope", "user", "caznicos", &exe, "mcp-stdio"]);
        assert_eq!(remove_args("codex", "caznicos"), ["mcp", "remove", "caznicos"]);
        assert_eq!(remove_args("gemini", "caznicos"), ["mcp", "remove", "--scope", "user", "caznicos"]);
    }

    #[test]
    fn the_terminal_snippet_removes_an_entry_the_client_has_first() {
        let launch =
            Launch { exe: PathBuf::from("/Users/me/My Apps/caznic connect.app/Contents/MacOS/caznicos"), ..launch() };
        let fresh = clients(&launch, |_| None);
        let claude = fresh.iter().find(|c| c.id == "claude-code").unwrap();
        // The snippet quotes for the platform's terminal: single quotes on macOS, double quotes on Windows.
        let path = if cfg!(windows) {
            "\"/Users/me/My Apps/caznic connect.app/Contents/MacOS/caznicos\""
        } else {
            "'/Users/me/My Apps/caznic connect.app/Contents/MacOS/caznicos'"
        };
        assert_eq!(claude.snippet, format!("claude mcp add --scope user caznicos -- {path} mcp-stdio"));
        let having = clients(&launch, |id| (id == "claude-code").then_some(State::Outdated));
        let claude = having.iter().find(|c| c.id == "claude-code").unwrap();
        assert!(claude.snippet.starts_with("claude mcp remove --scope user caznicos\nclaude mcp add"));
        assert_eq!(claude.state, Some(State::Outdated));
        if cfg!(windows) {
            assert_eq!(quote(r#"say "hi""#), r#""say \"hi\"""#);
        } else {
            assert_eq!(quote("it's"), r"'it'\''s'");
        }
    }

    #[test]
    fn a_disk_image_or_quarantine_copy_is_refused() {
        assert!(
            check_installed(Path::new(
                "/private/var/folders/x/AppTranslocation/1/d/caznic connect.app/Contents/MacOS/caznicos"
            ))
            .is_err()
        );
        assert!(check_installed(&std::env::current_exe().unwrap()).is_ok());
    }
}
