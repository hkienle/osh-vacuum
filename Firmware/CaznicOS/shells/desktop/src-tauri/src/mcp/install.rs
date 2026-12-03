//! Setup for known MCP clients (PLAN §8.5): a snippet to copy, and a one-click install where the client offers one.
//!
//! Each entry notes when and where it was checked, so it is easy to keep current. Last review: `VERIFIED_ON`.
//! - Claude Code: `claude mcp add --transport http` (code.claude.com/docs/en/mcp).
//! - Claude Desktop: its config file takes local commands only, so it gets our stdio proxy (`mcp-stdio`).
//!   Custom connectors are reached from Anthropic's servers and cannot see 127.0.0.1 (claude.com/docs/connectors).
//! - Cursor: install deep link with a base64 config (Cursor install-link docs, checked while planning; the docs page
//!   could not be reached on `VERIFIED_ON`).
//! - VS Code: `code --add-mcp` (code.visualstudio.com/docs/agents/reference/mcp-configuration). The
//!   `vscode:mcp/install` link is not documented, so there is no Install button.
//! - Codex: `codex mcp add <name> --url` (learn.chatgpt.com/docs/extend/mcp).
//! - OpenCode: `opencode mcp add <name> --url` (opencode.ai/docs/mcp-servers).

use std::path::PathBuf;

use base64::Engine as _;
use base64::engine::general_purpose::STANDARD as BASE64;
use serde::Serialize;
use serde_json::{Map, Value, json};

use super::STDIO_COMMAND;

pub const VERIFIED_ON: &str = "2026-12-03";
pub const SERVER_NAME: &str = "caznicos";

/// One row of the AI access panel (`McpClientSetup` in app/src/platform.ts).
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct ClientSetup {
    pub id: &'static str,
    pub name: &'static str,
    pub snippet: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub install: Option<&'static str>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub note: Option<String>,
}

/// What Install does for a client.
#[derive(Debug, Clone, PartialEq)]
pub enum Install {
    /// Opens a deep link; the client asks the user to confirm.
    OpenLink(String),
    /// Adds the stdio proxy to Claude Desktop's config file after the user confirmed.
    ClaudeDesktopConfig,
}

/// The rows for every known client. `url` is the server address, `exe` this app's binary.
pub fn clients(url: &str, exe: &str) -> Vec<ClientSetup> {
    vec![
        ClientSetup {
            id: "claude-code",
            name: "Claude Code",
            snippet: format!("claude mcp add --transport http {SERVER_NAME} {url}"),
            install: None,
            note: Some("Run in a terminal. Add --scope project to share it through the project's .mcp.json.".into()),
        },
        ClientSetup {
            id: "claude-desktop",
            name: "Claude Desktop",
            snippet: pretty(&json!({ "mcpServers": { SERVER_NAME: claude_desktop_entry(exe) } })),
            install: Some("config"),
            note: Some(
                "Adds CaznicOS to Claude Desktop's settings (a backup is kept). Restart Claude Desktop afterwards."
                    .into(),
            ),
        },
        ClientSetup {
            id: "cursor",
            name: "Cursor",
            snippet: pretty(&json!({ "mcpServers": { SERVER_NAME: { "url": url } } })),
            install: Some("deeplink"),
            note: Some("Opens Cursor, which asks you to add the server.".into()),
        },
        ClientSetup {
            id: "vscode",
            name: "VS Code",
            snippet: format!("code --add-mcp '{}'", json!({ "name": SERVER_NAME, "type": "http", "url": url })),
            install: None,
            note: Some("Run in a terminal, or add the server to the workspace's .mcp.json.".into()),
        },
        ClientSetup {
            id: "codex",
            name: "Codex",
            snippet: format!("codex mcp add {SERVER_NAME} --url {url}"),
            install: None,
            note: Some(format!(
                "Run in a terminal, or add [mcp_servers.{SERVER_NAME}] with url = \"{url}\" to ~/.codex/config.toml."
            )),
        },
        ClientSetup {
            id: "opencode",
            name: "OpenCode",
            snippet: format!("opencode mcp add {SERVER_NAME} --url {url}"),
            install: None,
            note: Some("Run in a terminal, or add it to opencode.json under mcp.servers with type \"remote\".".into()),
        },
    ]
}

/// What Install does for `client`, or None when it only offers a snippet.
pub fn install_for(client: &str, url: &str) -> Option<Install> {
    match client {
        "cursor" => Some(Install::OpenLink(cursor_link(url))),
        "claude-desktop" => Some(Install::ClaudeDesktopConfig),
        _ => None,
    }
}

pub fn cursor_link(url: &str) -> String {
    let config = BASE64.encode(json!({ "url": url }).to_string());
    format!("cursor://anysphere.cursor-deeplink/mcp/install?name={SERVER_NAME}&config={config}")
}

/// Claude Desktop's settings file, if Claude Desktop has been run on this computer: macOS
/// `~/Library/Application Support/Claude/`, Windows `%APPDATA%\Claude\` (both are `dirs::config_dir()`).
pub fn claude_desktop_config() -> Option<PathBuf> {
    let folder = dirs::config_dir()?.join("Claude");
    folder.is_dir().then(|| folder.join("claude_desktop_config.json"))
}

/// Adds (or replaces) our entry in Claude Desktop's settings and keeps everything else. `existing` is the current
/// file, if any.
pub fn merge_claude_desktop(existing: Option<&str>, exe: &str) -> Result<String, String> {
    let mut root: Value = match existing.map(str::trim) {
        None | Some("") => json!({}),
        Some(text) => serde_json::from_str(text)
            .map_err(|e| format!("Claude Desktop's settings file is not valid JSON ({e}); nothing was changed."))?,
    };
    let Some(object) = root.as_object_mut() else {
        return Err("Claude Desktop's settings file has an unexpected shape; nothing was changed.".into());
    };
    let servers = object.entry("mcpServers").or_insert_with(|| Value::Object(Map::new()));
    let Some(servers) = servers.as_object_mut() else {
        return Err("\"mcpServers\" in Claude Desktop's settings is not an object; nothing was changed.".into());
    };
    servers.insert(SERVER_NAME.into(), claude_desktop_entry(exe));
    Ok(pretty(&root) + "\n")
}

fn claude_desktop_entry(exe: &str) -> Value {
    json!({ "command": exe, "args": [STDIO_COMMAND] })
}

fn pretty(value: &Value) -> String {
    serde_json::to_string_pretty(value).expect("JSON values always serialise")
}

#[cfg(test)]
mod tests {
    use super::*;

    const URL: &str = "http://127.0.0.1:47821/mcp";

    #[test]
    fn every_snippet_names_the_server() {
        for client in clients(URL, "/Applications/CaznicOS.app/Contents/MacOS/caznicos") {
            assert!(client.snippet.contains(SERVER_NAME), "{}", client.id);
            let needs_url = client.id != "claude-desktop";
            assert_eq!(client.snippet.contains(URL), needs_url, "{}", client.id);
        }
    }

    #[test]
    fn only_clients_with_an_install_offer_the_button() {
        for client in clients(URL, "caznicos") {
            assert_eq!(client.install.is_some(), install_for(client.id, URL).is_some(), "{}", client.id);
        }
    }

    #[test]
    fn cursor_link_carries_the_url_as_base64_json() {
        let link = cursor_link(URL);
        let config = link.split("config=").nth(1).unwrap();
        let decoded: Value = serde_json::from_slice(&BASE64.decode(config).unwrap()).unwrap();
        assert_eq!(decoded, json!({ "url": URL }));
        assert!(link.starts_with("cursor://anysphere.cursor-deeplink/mcp/install?name=caznicos&"));
    }

    #[test]
    fn adds_itself_to_claude_desktop_and_keeps_other_settings() {
        let existing = r#"{"mcpServers":{"files":{"command":"npx","args":["fs"]}},"theme":"dark"}"#;
        let merged: Value =
            serde_json::from_str(&merge_claude_desktop(Some(existing), "/bin/caznicos").unwrap()).unwrap();
        assert_eq!(merged["theme"], "dark");
        assert_eq!(merged["mcpServers"]["files"]["command"], "npx");
        assert_eq!(merged["mcpServers"]["caznicos"], json!({"command": "/bin/caznicos", "args": ["mcp-stdio"]}));
    }

    #[test]
    fn starts_a_new_claude_desktop_file_and_refuses_a_broken_one() {
        let fresh: Value = serde_json::from_str(&merge_claude_desktop(None, "caznicos").unwrap()).unwrap();
        assert_eq!(fresh["mcpServers"]["caznicos"]["args"][0], "mcp-stdio");
        assert!(merge_claude_desktop(Some("{not json"), "caznicos").is_err());
        assert!(merge_claude_desktop(Some(r#"{"mcpServers": []}"#), "caznicos").is_err());
    }
}
