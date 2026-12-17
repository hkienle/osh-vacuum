//! What each MCP client already has under our entry name, read from its own settings file (read only). An entry is
//! ours only by what it starts, never by its name alone: `connected` starts this app's binary as the stdio proxy,
//! `outdated` starts another copy of CaznicOS (the app moved, an older build) or the HTTP address the earlier setup
//! wrote, `foreign` is something else that happens to use the name, which Connect replaces only after asking.

use std::path::{Path, PathBuf};

use serde::Serialize;
use serde_json::Value;

use super::install::Launch;
use super::{DEFAULT_PORT, STDIO_COMMAND, server};

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum State {
    Connected,
    Outdated,
    Foreign,
}

/// Where the clients keep their settings. `under(home)` for tests; `current()` follows `CLAUDE_CONFIG_DIR` and
/// `CODEX_HOME` as the clients do.
#[derive(Debug, Clone)]
pub struct Places {
    pub home: PathBuf,
    /// The platform's settings folder (macOS `~/Library/Application Support`, Windows `%APPDATA%`).
    pub config: PathBuf,
    pub claude_code: PathBuf,
    pub codex: PathBuf,
}

impl Places {
    pub fn under(home: &Path, config: &Path) -> Self {
        Self {
            home: home.into(),
            config: config.into(),
            claude_code: home.join(".claude.json"),
            codex: home.join(".codex/config.toml"),
        }
    }

    pub fn current() -> Option<Self> {
        let mut places = Self::under(&dirs::home_dir()?, &dirs::config_dir()?);
        if let Some(dir) = std::env::var_os("CLAUDE_CONFIG_DIR") {
            places.claude_code = PathBuf::from(dir).join(".claude.json");
        }
        if let Some(dir) = std::env::var_os("CODEX_HOME") {
            places.codex = PathBuf::from(dir).join("config.toml");
        }
        Some(places)
    }

    /// Claude Desktop's folder.
    pub fn claude(&self) -> PathBuf {
        self.config.join("Claude")
    }

    /// The JSON settings file of `client` and the key its servers stand under.
    fn json_file(&self, client: &str) -> Option<(PathBuf, &'static str)> {
        Some(match client {
            "claude-code" => (self.claude_code.clone(), "mcpServers"),
            "gemini" => (self.home.join(".gemini/settings.json"), "mcpServers"),
            "cursor" => (self.home.join(".cursor/mcp.json"), "mcpServers"),
            "vscode" => (self.config.join("Code/User/mcp.json"), "servers"),
            "lmstudio" => (self.home.join(".lmstudio/mcp.json"), "mcpServers"),
            "windsurf" => (self.home.join(".codeium/windsurf/mcp_config.json"), "mcpServers"),
            _ => return None,
        })
    }
}

/// What a client's entry starts.
#[derive(Debug, Default, PartialEq)]
struct Entry {
    command: Option<String>,
    args: Vec<String>,
    url: Option<String>,
}

impl Entry {
    fn from_json(entry: &Value) -> Self {
        let strings = |v: Option<&Value>| -> Vec<String> {
            v.and_then(Value::as_array)
                .map(|a| a.iter().filter_map(Value::as_str).map(str::to_owned).collect())
                .unwrap_or_default()
        };
        // OpenCode writes the command and its arguments as one array.
        let (command, args) = match entry.get("command") {
            Some(Value::Array(_)) => {
                let mut words = strings(entry.get("command"));
                let command = (!words.is_empty()).then(|| words.remove(0));
                (command, words)
            }
            other => (other.and_then(Value::as_str).map(str::to_owned), strings(entry.get("args"))),
        };
        let url = ["url", "httpUrl", "serverUrl"]
            .iter()
            .find_map(|k| entry.get(*k).and_then(Value::as_str))
            .map(str::to_owned);
        Self { command, args, url }
    }

    fn state(&self, launch: &Launch) -> State {
        let proxy = self.args == [STDIO_COMMAND];
        match self.command.as_deref() {
            Some(command) if proxy && Path::new(command) == launch.exe => State::Connected,
            Some(command) if proxy && is_caznicos_binary(command) => State::Outdated,
            _ if self.url.as_deref().is_some_and(is_our_address) => State::Outdated,
            _ => State::Foreign,
        }
    }
}

fn is_caznicos_binary(command: &str) -> bool {
    Path::new(command).file_stem().is_some_and(|stem| stem.eq_ignore_ascii_case("caznicos"))
}

/// An address of this app's server as the earlier setup wrote it: loopback, a port the server may take, `/mcp`.
fn is_our_address(url: &str) -> bool {
    let Some(rest) = url.strip_prefix("http://") else { return false };
    let Some((host, rest)) = rest.split_once(':') else { return false };
    let Some((port, path)) = rest.split_once('/') else { return false };
    let ports = DEFAULT_PORT..DEFAULT_PORT.saturating_add(server::PORT_ATTEMPTS);
    matches!(host, "127.0.0.1" | "localhost")
        && port.parse().is_ok_and(|p| ports.contains(&p))
        && path.trim_end_matches('/') == "mcp"
}

/// What `client` has under the name `launch.name`, or None when it has nothing (or its file cannot be read).
pub fn state(places: &Places, client: &str, launch: &Launch) -> Option<State> {
    match client {
        "claude-desktop" => claude_desktop_state(places, launch),
        "codex" => codex_entry(&read(&places.codex)?, &launch.name).map(|e| e.state(launch)),
        "opencode" => {
            let text = read(&places.home.join(".config/opencode/opencode.json"))?;
            let root = parse_jsonc(&text)?;
            let mcp = root.get("mcp")?;
            let entry = mcp.get("servers").and_then(|s| s.get(&launch.name)).or_else(|| mcp.get(&launch.name))?;
            Some(Entry::from_json(entry).state(launch))
        }
        _ => {
            let (file, key) = places.json_file(client)?;
            let root = parse_jsonc(&read(&file)?)?;
            Some(Entry::from_json(root.get(key)?.get(&launch.name)?).state(launch))
        }
    }
}

/// Claude Desktop: the extension of our name, and an entry in its settings file the earlier setup wrote, which
/// Connect moves into the extension (so it counts as outdated).
fn claude_desktop_state(places: &Places, launch: &Launch) -> Option<State> {
    if old_claude_entry(places, launch).is_some() {
        return Some(State::Outdated);
    }
    let text = read(&places.claude().join("extensions-installations.json"))?;
    let root: Value = serde_json::from_str(&text).ok()?;
    let extension = claude_extensions(&root, &launch.name).next()?;
    let config = extension.pointer("/manifest/server/mcp_config").unwrap_or(&Value::Null);
    Some(Entry::from_json(config).state(launch))
}

/// The installed Claude extensions named `name` (Claude matches an extension by its name).
fn claude_extensions<'a>(root: &'a Value, name: &'a str) -> impl Iterator<Item = &'a Value> + 'a {
    root.get("extensions")
        .and_then(Value::as_object)
        .into_iter()
        .flat_map(|list| list.values())
        .filter(move |e| e.pointer("/manifest/name").and_then(Value::as_str) == Some(name))
}

/// The versions of Claude's installed extensions named `name`, as Claude lists them.
pub fn claude_extension_versions(places: &Places, name: &str) -> Vec<String> {
    let Some(root) = read(&places.claude().join("extensions-installations.json"))
        .and_then(|t| serde_json::from_str::<Value>(&t).ok())
    else {
        return Vec::new();
    };
    claude_extensions(&root, name)
        .filter_map(|e| {
            e.get("version").or_else(|| e.pointer("/manifest/version")).and_then(Value::as_str).map(str::to_owned)
        })
        .collect()
}

/// Claude Desktop's settings file and its text, when it holds our entry as the earlier setup wrote it (this app's
/// stdio proxy, any copy). Never another server of the same name.
pub fn old_claude_entry(places: &Places, launch: &Launch) -> Option<(PathBuf, String)> {
    let file = places.claude().join("claude_desktop_config.json");
    let text = read(&file)?;
    let root: Value = serde_json::from_str(&text).ok()?;
    let entry = Entry::from_json(root.get("mcpServers")?.get(&launch.name)?);
    (entry.state(launch) != State::Foreign && entry.url.is_none()).then_some((file, text))
}

/// The settings text without our old entry, cut out of the text itself: everything else stays as Claude wrote it
/// (key order, numbers such as `1.50` or large integers, spacing). None when there is no such entry, or when the cut
/// text would differ from the file in anything but that entry.
pub fn without_entry(text: &str, name: &str) -> Option<String> {
    let (top, _) = members(text, 0)?;
    let servers = top.iter().find(|member| member.key == "mcpServers")?;
    let (list, end) = members(text, servers.value)?;
    let index = list.iter().position(|member| member.key == name)?;
    // With the separator: the comma after it, or before it when it is the last one; `{}` when it is the only one.
    let cut = match (index.checked_sub(1).map(|i| &list[i]), list.get(index + 1)) {
        (_, Some(next)) => list[index].start..next.start,
        (Some(previous), None) => previous.end..list[index].end,
        (None, None) => servers.value + 1..end - 1,
    };
    let cleaned = format!("{}{}", &text[..cut.start], &text[cut.end..]);
    let mut expected: Value = serde_json::from_str(text).ok()?;
    expected.get_mut("mcpServers")?.as_object_mut()?.remove(name)?;
    (serde_json::from_str::<Value>(&cleaned).ok()? == expected).then_some(cleaned)
}

/// One member of a JSON object in the text: its key, where it starts (the key's quote), where its value starts and
/// where the value ends.
struct Member {
    key: String,
    start: usize,
    value: usize,
    end: usize,
}

/// The members of the object whose `{` is at or after `at` (after white space), and the offset after its `}`.
fn members(text: &str, at: usize) -> Option<(Vec<Member>, usize)> {
    let bytes = text.as_bytes();
    let mut at = skip_space(bytes, at);
    if bytes.get(at) != Some(&b'{') {
        return None;
    }
    at += 1;
    let mut list = Vec::new();
    loop {
        at = skip_space(bytes, at);
        if bytes.get(at) == Some(&b'}') {
            return Some((list, at + 1));
        }
        if !list.is_empty() {
            (bytes.get(at) == Some(&b',')).then_some(())?;
            at = skip_space(bytes, at + 1);
        }
        let start = at;
        at = skip_string(bytes, at)?;
        let key: String = serde_json::from_str(&text[start..at]).ok()?;
        at = skip_space(bytes, at);
        (bytes.get(at) == Some(&b':')).then_some(())?;
        let value = skip_space(bytes, at + 1);
        at = skip_value(bytes, value)?;
        list.push(Member { key, start, value, end: at });
    }
}

fn skip_space(bytes: &[u8], mut at: usize) -> usize {
    while matches!(bytes.get(at), Some(b' ' | b'\t' | b'\n' | b'\r')) {
        at += 1;
    }
    at
}

/// The offset after the string whose `"` is at `at`.
fn skip_string(bytes: &[u8], mut at: usize) -> Option<usize> {
    (bytes.get(at) == Some(&b'"')).then_some(())?;
    at += 1;
    loop {
        match bytes.get(at)? {
            b'\\' => at += 2,
            b'"' => return Some(at + 1),
            _ => at += 1,
        }
    }
}

/// The offset after the value that starts at `at`: a string, a nested object or array, or a number or literal.
fn skip_value(bytes: &[u8], mut at: usize) -> Option<usize> {
    match bytes.get(at)? {
        b'"' => skip_string(bytes, at),
        b'{' | b'[' => {
            let mut depth = 0usize;
            loop {
                match bytes.get(at)? {
                    b'"' => {
                        at = skip_string(bytes, at)?;
                        continue;
                    }
                    b'{' | b'[' => depth += 1,
                    b'}' | b']' => {
                        depth -= 1;
                        if depth == 0 {
                            return Some(at + 1);
                        }
                    }
                    _ => {}
                }
                at += 1;
            }
        }
        _ => {
            let start = at;
            while bytes.get(at).is_some_and(|c| !matches!(c, b',' | b'}' | b']' | b' ' | b'\t' | b'\n' | b'\r')) {
                at += 1;
            }
            (at > start).then_some(at)
        }
    }
}

/// Codex's `[mcp_servers.<name>]` table, as `codex mcp add` writes it.
fn codex_entry(text: &str, name: &str) -> Option<Entry> {
    let root: toml::Table = text.parse().ok()?;
    let table = root.get("mcp_servers")?.get(name)?;
    let strings = |key: &str| -> Vec<String> {
        table
            .get(key)
            .and_then(|v| v.as_array())
            .map(|a| a.iter().filter_map(|v| v.as_str()).map(str::to_owned).collect())
            .unwrap_or_default()
    };
    Some(Entry {
        command: table.get("command").and_then(|v| v.as_str()).map(str::to_owned),
        args: strings("args"),
        url: table.get("url").and_then(|v| v.as_str()).map(str::to_owned),
    })
}

fn read(path: &Path) -> Option<String> {
    std::fs::read_to_string(path).ok()
}

/// JSON, or JSON with comments and trailing commas (VS Code's and OpenCode's files allow both).
fn parse_jsonc(text: &str) -> Option<Value> {
    serde_json::from_str(text).ok().or_else(|| serde_json::from_str(&strip_jsonc(text)).ok())
}

/// Removes `//` and `/* */` comments, then commas before `}` or `]`; strings stay as they are.
fn strip_jsonc(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    let mut chars = text.chars().peekable();
    let mut in_string = false;
    while let Some(c) = chars.next() {
        if in_string {
            out.push(c);
            if c == '\\' {
                out.extend(chars.next());
            } else if c == '"' {
                in_string = false;
            }
            continue;
        }
        match (c, chars.peek()) {
            ('/', Some('/')) => while chars.next_if(|n| *n != '\n').is_some() {},
            ('/', Some('*')) => {
                chars.next();
                let mut last = ' ';
                for n in chars.by_ref() {
                    if last == '*' && n == '/' {
                        break;
                    }
                    last = n;
                }
                out.push(' ');
            }
            _ => {
                in_string = c == '"';
                out.push(c);
            }
        }
    }
    let mut clean = String::with_capacity(out.len());
    let (mut in_string, mut escaped) = (false, false);
    for (i, c) in out.char_indices() {
        if in_string {
            in_string = escaped || c != '"';
            escaped = !escaped && c == '\\';
        } else if c == '"' {
            in_string = true;
        } else if c == ',' && out[i + 1..].trim_start().starts_with(['}', ']']) {
            continue;
        }
        clean.push(c);
    }
    clean
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::mcp::install::tests::launch;

    struct Home(PathBuf);

    impl Home {
        fn new() -> Self {
            let dir = std::env::temp_dir().join(format!("caznicos-entries-{}", uuid::Uuid::new_v4().simple()));
            std::fs::create_dir_all(&dir).unwrap();
            Self(dir)
        }

        fn places(&self) -> Places {
            Places::under(&self.0, &self.0.join("Library/Application Support"))
        }

        fn write(&self, file: &str, text: &str) {
            let path = self.0.join(file);
            std::fs::create_dir_all(path.parent().unwrap()).unwrap();
            std::fs::write(path, text).unwrap();
        }
    }

    impl Drop for Home {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(&self.0);
        }
    }

    const EXE: &str = "/Applications/caznic connect.app/Contents/MacOS/caznicos";

    #[test]
    fn entries_are_ours_by_what_they_start_never_by_name_alone() {
        let home = Home::new();
        let places = home.places();
        let launch = launch();
        home.write(".claude.json", &format!(r#"{{"numStartups":3,"mcpServers":{{"caznicos":{{"type":"stdio","command":"{EXE}","args":["mcp-stdio"]}}}}}}"#));
        home.write(".gemini/settings.json", r#"{"mcpServers":{"caznicos":{"httpUrl":"http://127.0.0.1:47822/mcp"}}}"#);
        home.write(".cursor/mcp.json", r#"{"mcpServers":{"caznicos":{"command":"/Volumes/Old/CaznicOS.app/Contents/MacOS/caznicos","args":["mcp-stdio"]}}}"#);
        home.write(".lmstudio/mcp.json", r#"{"mcpServers":{"caznicos":{"command":"npx","args":["caznicos-mcp"]}}}"#);
        home.write(".codeium/windsurf/mcp_config.json", r#"{"mcpServers":{"other":{"command":"npx"}}}"#);
        home.write(
            "Library/Application Support/Code/User/mcp.json",
            "// VS Code allows comments\n{\"servers\": {\"caznicos\": {\"type\": \"http\", \"url\": \"http://localhost:9999/mcp\",},},}",
        );
        let state = |client| super::state(&places, client, &launch);
        assert_eq!(state("claude-code"), Some(State::Connected));
        assert_eq!(state("gemini"), Some(State::Outdated), "the address the earlier setup wrote");
        assert_eq!(state("cursor"), Some(State::Outdated), "another copy of the app");
        assert_eq!(state("lmstudio"), Some(State::Foreign));
        assert_eq!(state("vscode"), Some(State::Foreign), "a port this app never takes");
        assert_eq!(state("windsurf"), None);
        assert_eq!(state("goose"), None);
        assert_eq!(state("codex"), None, "no file");
    }

    #[test]
    fn codex_and_opencode_are_read_from_their_own_formats() {
        let home = Home::new();
        let places = home.places();
        let launch = launch();
        home.write(
            ".codex/config.toml",
            &format!("model = \"x\"\n[mcp_servers.kicad]\ncommand = \"node\"\n[mcp_servers.caznicos]\ncommand = \"{EXE}\"\nargs = [\"mcp-stdio\"]\n[mcp_servers.caznicos.env]\nA = \"1\"\n"),
        );
        home.write(
            ".config/opencode/opencode.json",
            &format!(r#"{{"mcp":{{"servers":{{"caznicos":{{"type":"local","command":["{EXE}","mcp-stdio"]}}}}}}}}"#),
        );
        assert_eq!(state(&places, "codex", &launch), Some(State::Connected));
        assert_eq!(state(&places, "opencode", &launch), Some(State::Connected));
        // OpenCode 1.x keeps the entry directly under mcp.
        home.write(
            ".config/opencode/opencode.json",
            r#"{"mcp":{"caznicos":{"type":"remote","url":"http://127.0.0.1:47821/mcp"}}}"#,
        );
        assert_eq!(state(&places, "opencode", &launch), Some(State::Outdated));
    }

    #[test]
    fn claude_desktop_has_an_extension_or_the_entry_the_earlier_setup_wrote() {
        let home = Home::new();
        let places = home.places();
        let launch = launch();
        assert_eq!(state(&places, "claude-desktop", &launch), None);

        home.write(
            "Library/Application Support/Claude/extensions-installations.json",
            &format!(r#"{{"extensions":{{"local.mcpb.caznicos.caznicos":{{"version":"0.1.1","manifest":{{"name":"caznicos","version":"0.1.1","server":{{"mcp_config":{{"command":"{EXE}","args":["mcp-stdio"]}}}}}}}},"ant.dir.blender":{{"version":"1.0.1","manifest":{{"name":"Blender"}}}}}}}}"#),
        );
        assert_eq!(state(&places, "claude-desktop", &launch), Some(State::Connected));
        assert_eq!(claude_extension_versions(&places, "caznicos"), ["0.1.1"]);
        assert!(claude_extension_versions(&places, "caznicos-dev").is_empty());

        let old = r#"{"mcpServers":{"files":{"command":"npx"},"caznicos":{"command":"/x/target/release/caznicos","args":["mcp-stdio"]}},"theme":"dark"}"#;
        home.write("Library/Application Support/Claude/claude_desktop_config.json", old);
        assert_eq!(state(&places, "claude-desktop", &launch), Some(State::Outdated));
        let (file, text) = old_claude_entry(&places, &launch).unwrap();
        assert!(file.ends_with("Claude/claude_desktop_config.json"));
        let cleaned: Value = serde_json::from_str(&without_entry(&text, "caznicos").unwrap()).unwrap();
        assert_eq!(cleaned["theme"], "dark");
        assert_eq!(cleaned["mcpServers"]["files"]["command"], "npx");
        assert!(cleaned["mcpServers"].get("caznicos").is_none());

        // Another server named like ours is never taken for the old entry.
        home.write(
            "Library/Application Support/Claude/claude_desktop_config.json",
            r#"{"mcpServers":{"caznicos":{"command":"npx"}}}"#,
        );
        assert!(old_claude_entry(&places, &launch).is_none());
    }

    #[test]
    fn removing_the_old_entry_keeps_the_rest_of_the_text_as_it_was() {
        let ours = r#""caznicos": {"command": "/x/caznicos", "args": ["mcp-stdio"], "env": {"A": "}\"]"}}"#;
        let other = r#""files": {"command": "npx", "args": ["-y", "a,b"]}"#;
        let file = |servers: &str| {
            format!(
                "{{\n  \"zoom\": 1.50,\n  \"id\": 12345678901234567890,\n  \"mcpServers\": {{{servers}}},\n  \"a\": \"\\u00e9\"\n}}\n"
            )
        };
        let cases = [
            (format!("\n    {ours},\n    {other}\n  "), format!("\n    {other}\n  ")),
            (format!("\n    {other},\n    {ours}\n  "), format!("\n    {other}\n  ")),
            (format!("{other}, {ours}, {other}"), format!("{other}, {other}")),
            (format!("\n    {ours}\n  "), String::new()),
        ];
        for (before, after) in cases {
            assert_eq!(without_entry(&file(&before), "caznicos"), Some(file(&after)), "{before}");
        }
        assert_eq!(without_entry(&file(other), "caznicos"), None, "nothing to remove");
        assert_eq!(without_entry(r#"{"mcpServers": {"caznicos": {}"#, "caznicos"), None, "cut off");
        let nested = r#"{"other": {"mcpServers": {"caznicos": {}}}, "mcpServers": {"caznicos": {}, "b": 1}}"#;
        assert_eq!(
            without_entry(nested, "caznicos").as_deref(),
            Some(r#"{"other": {"mcpServers": {"caznicos": {}}}, "mcpServers": {"b": 1}}"#)
        );
    }

    #[test]
    fn jsonc_keeps_strings_and_drops_comments_and_trailing_commas() {
        let text = "{\n  // a comment\n  \"url\": \"http://x/y\", /* block */\n  \"list\": [1, 2, /* c */ ],\n}";
        assert_eq!(parse_jsonc(text), Some(serde_json::json!({ "url": "http://x/y", "list": [1, 2] })));
        assert_eq!(parse_jsonc(r#"{"a": "b, }"}"#), Some(serde_json::json!({ "a": "b, }" })));
    }
}
