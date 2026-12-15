//! The command-line clients (Claude Code, Codex, Gemini CLI): finding their tool and running its own `mcp` commands.
//!
//! An app starts with the system's short PATH, and some tools are on no PATH at all (ChatGPT brings Codex inside its
//! app, Claude Desktop keeps its own Claude Code). So the user's login shell is asked first, then the usual install
//! folders, then the copies inside apps.

use std::io::Read;
use std::path::{Path, PathBuf};
use std::process::{Command, Output, Stdio};
use std::time::{Duration, Instant};

use super::install::{self, Launch};

#[cfg(unix)]
const LOOKUP_TIME: Duration = Duration::from_secs(5);
/// How long a client's own `mcp add` or `mcp remove` may take.
const CLI_TIME: Duration = Duration::from_secs(20);

pub fn find(name: &str) -> Option<PathBuf> {
    let home = dirs::home_dir()?;
    let config = dirs::config_dir().unwrap_or_else(|| home.clone());
    candidates(name, &home, &config, login_shell_lookup(name)).into_iter().find(|p| executable(p))
}

/// Where `name` may be installed, in the order it is looked for.
fn candidates(name: &str, home: &Path, config: &Path, from_shell: Option<PathBuf>) -> Vec<PathBuf> {
    let mut list: Vec<PathBuf> = from_shell.into_iter().collect();
    if cfg!(windows) {
        let appdata = config.join("npm");
        list.extend(["cmd", "exe"].map(|ext| appdata.join(format!("{name}.{ext}"))));
        list.extend(
            std::env::var_os("PATH")
                .iter()
                .flat_map(std::env::split_paths)
                .flat_map(|dir| ["exe", "cmd"].map(|ext| dir.join(format!("{name}.{ext}")))),
        );
        return list;
    }
    for folder in [".local/bin", ".claude/local", ".volta/bin", ".bun/bin", ".npm-global/bin", ".asdf/shims"] {
        list.push(home.join(folder).join(name));
    }
    // Node version managers keep a folder per version: the newest first.
    list.extend(newest_versions(&home.join(".nvm/versions/node")).into_iter().map(|v| v.join("bin").join(name)));
    list.extend(
        newest_versions(&home.join(".local/share/fnm/node-versions"))
            .into_iter()
            .map(|v| v.join("installation/bin").join(name)),
    );
    for folder in ["/opt/homebrew/bin", "/usr/local/bin", "/usr/bin"] {
        list.push(Path::new(folder).join(name));
    }
    match name {
        "codex" => {
            for apps in [PathBuf::from("/Applications"), home.join("Applications")] {
                list.push(apps.join("ChatGPT.app/Contents/Resources/codex-cli/bin/codex"));
            }
        }
        // Claude Desktop's own Claude Code: `claude-code/<version>/<build>/claude.app/Contents/MacOS/claude`.
        "claude" => list.extend(newest_versions(&config.join("Claude/claude-code")).iter().flat_map(|version| {
            std::fs::read_dir(version)
                .into_iter()
                .flatten()
                .flatten()
                .map(|build| build.path().join("claude.app/Contents/MacOS/claude"))
        })),
        _ => {}
    }
    list
}

/// The version folders below `root` (`v22.3.0`, `2.1.334` …), the newest first.
fn newest_versions(root: &Path) -> Vec<PathBuf> {
    let number =
        |name: &str| name.trim_start_matches('v').split('.').map(|p| p.parse::<u64>().unwrap_or(0)).collect::<Vec<_>>();
    let mut versions: Vec<PathBuf> =
        std::fs::read_dir(root).into_iter().flatten().flatten().map(|e| e.path()).filter(|p| p.is_dir()).collect();
    versions.sort_by_key(|p| std::cmp::Reverse(number(&p.file_name().unwrap_or_default().to_string_lossy())));
    versions
}

/// What the user's shell finds for `name`, interactive and login, so its profile sets the PATH as in a terminal. A
/// shell that hangs (a prompt in its rc file) is given up.
#[cfg(unix)]
fn login_shell_lookup(name: &str) -> Option<PathBuf> {
    let shell = std::env::var_os("SHELL").filter(|s| !s.is_empty()).unwrap_or_else(|| "/bin/zsh".into());
    let mut command = Command::new(shell);
    command.args(["-ilc", &format!("command -v {name}")]);
    let out = output_within(command, LOOKUP_TIME)?;
    let found = String::from_utf8_lossy(&out.stdout).lines().map(str::trim).rfind(|l| l.starts_with('/'))?.to_owned();
    Some(PathBuf::from(found))
}

#[cfg(not(unix))]
fn login_shell_lookup(_name: &str) -> Option<PathBuf> {
    None
}

fn executable(path: &Path) -> bool {
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        std::fs::metadata(path).is_ok_and(|m| m.is_file() && m.permissions().mode() & 0o111 != 0)
    }
    #[cfg(not(unix))]
    {
        path.is_file()
    }
}

/// Runs `command` without input and collects its output, or kills it after `limit`. Both outputs are read while it
/// runs: a tool that writes more than a pipe holds would otherwise wait for a reader forever.
fn output_within(mut command: Command, limit: Duration) -> Option<Output> {
    let mut child = command.stdin(Stdio::null()).stdout(Stdio::piped()).stderr(Stdio::piped()).spawn().ok()?;
    let drain = |pipe: Option<Box<dyn Read + Send>>| {
        std::thread::spawn(move || {
            let mut bytes = Vec::new();
            if let Some(mut pipe) = pipe {
                let _ = pipe.read_to_end(&mut bytes);
            }
            bytes
        })
    };
    let stdout = drain(child.stdout.take().map(|p| Box::new(p) as Box<dyn Read + Send>));
    let stderr = drain(child.stderr.take().map(|p| Box::new(p) as Box<dyn Read + Send>));
    let start = Instant::now();
    let status = loop {
        match child.try_wait() {
            Ok(Some(status)) => break status,
            Ok(None) if start.elapsed() < limit => std::thread::sleep(Duration::from_millis(50)),
            _ => {
                let _ = child.kill();
                let _ = child.wait();
                return None;
            }
        }
    };
    Some(Output { status, stdout: stdout.join().unwrap_or_default(), stderr: stderr.join().unwrap_or_default() })
}

/// Runs the client's own command. A failure carries what the tool said (its last lines, shortened).
pub fn run(cli: &Path, args: &[String]) -> Result<(), String> {
    let mut command = Command::new(cli);
    command.args(args);
    let out = output_within(command, CLI_TIME).ok_or("it did not answer")?;
    if out.status.success() {
        return Ok(());
    }
    let said = String::from_utf8_lossy(if out.stderr.is_empty() { &out.stdout } else { &out.stderr }).trim().to_owned();
    let said: String = said.chars().rev().take(300).collect::<Vec<_>>().into_iter().rev().collect();
    Err(if said.is_empty() { format!("it ended with {}", out.status) } else { said })
}

/// The tool's own `mcp remove` for the entry the client has (`has_entry`), then `mcp add`. Nothing is added while an
/// old entry stays: a second one of the same name would be a duplicate (in Codex an invalid file).
pub fn connect(cli: &Path, client: &str, launch: &Launch, has_entry: bool) -> Result<String, String> {
    let name = install::label(client);
    if has_entry {
        run(cli, &install::remove_args(client, &launch.name))
            .map_err(|said| format!("{name} kept its old entry, so nothing was added: {said}"))?;
    }
    run(cli, &install::add_args(client, launch))
        .map_err(|said| format!("{name} did not add caznic connect: {said}"))?;
    Ok(format!("Added to {name}. Start a new {name} session to use caznic connect."))
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;

    fn temp() -> PathBuf {
        let dir = std::env::temp_dir().join(format!("caznicos-cli-{}", uuid::Uuid::new_v4().simple()));
        std::fs::create_dir_all(&dir).unwrap();
        dir
    }

    #[test]
    fn codex_is_also_found_inside_chatgpt_and_claude_code_inside_claude() {
        let home = temp();
        let config = home.join("Library/Application Support");
        let codex = candidates("codex", &home, &config, None);
        assert!(codex.contains(&PathBuf::from("/Applications/ChatGPT.app/Contents/Resources/codex-cli/bin/codex")));
        assert_eq!(candidates("codex", &home, &config, Some("/x/codex".into()))[0], PathBuf::from("/x/codex"));

        let root = config.join("Claude/claude-code");
        for version in ["2.1.9", "2.1.334", "2.1.40"] {
            std::fs::create_dir_all(root.join(version).join("0a42")).unwrap();
        }
        let claude = candidates("claude", &home, &config, None);
        let bundled: Vec<_> = claude.iter().filter(|p| p.starts_with(&root)).collect();
        assert_eq!(bundled[0], &root.join("2.1.334/0a42/claude.app/Contents/MacOS/claude"));
        assert_eq!(bundled.len(), 3);
        std::fs::remove_dir_all(&home).unwrap();
    }

    #[test]
    fn tools_of_a_node_version_manager_are_found_newest_first() {
        let home = temp();
        for version in ["v18.20.1", "v22.3.0", "v20.11.0"] {
            std::fs::create_dir_all(home.join(".nvm/versions/node").join(version).join("bin")).unwrap();
        }
        let gemini = candidates("gemini", &home, &home, None);
        let nvm: Vec<_> = gemini.iter().filter(|p| p.starts_with(home.join(".nvm"))).collect();
        assert_eq!(nvm[0], &home.join(".nvm/versions/node/v22.3.0/bin/gemini"));
        std::fs::remove_dir_all(&home).unwrap();
    }

    #[test]
    fn a_command_that_hangs_is_given_up_and_a_chatty_one_does_not_block() {
        let mut sleep = Command::new("/bin/sleep");
        sleep.arg("5");
        let start = Instant::now();
        assert!(output_within(sleep, Duration::from_millis(200)).is_none());
        assert!(start.elapsed() < Duration::from_secs(2));

        let mut chatty = Command::new("/bin/sh");
        chatty.args(["-c", "head -c 300000 /dev/zero | tr '\\0' a; head -c 200000 /dev/zero | tr '\\0' b >&2"]);
        let out = output_within(chatty, Duration::from_secs(5)).expect("it ends");
        assert_eq!((out.stdout.len(), out.stderr.len()), (300_000, 200_000));
    }

    /// A stand-in for a client's tool: writes its arguments as one line of `log`, fails for `fail`.
    fn fake_tool(dir: &Path, fail: &str) -> PathBuf {
        let tool = dir.join("tool");
        let log = dir.join("log");
        let script = format!(
            "#!/bin/sh\necho \"$*\" >> '{}'\ncase \"$*\" in *{fail}*) echo 'refused' >&2; exit 1;; esac\n",
            log.display()
        );
        std::fs::write(&tool, script).unwrap();
        std::fs::set_permissions(&tool, std::os::unix::fs::PermissionsExt::from_mode(0o755)).unwrap();
        tool
    }

    #[test]
    fn connect_removes_the_entry_the_client_has_then_adds_and_adds_nothing_while_it_stays() {
        let dir = temp();
        let launch = crate::mcp::install::tests::launch();
        let exe = launch.command();
        let log = || std::fs::read_to_string(dir.join("log")).unwrap_or_default();

        let tool = fake_tool(&dir, "never");
        assert!(connect(&tool, "claude-code", &launch, true).unwrap().starts_with("Added to Claude Code."));
        assert_eq!(
            log(),
            format!("mcp remove --scope user caznicos\nmcp add --scope user caznicos -- {exe} mcp-stdio\n")
        );

        std::fs::remove_file(dir.join("log")).unwrap();
        connect(&tool, "codex", &launch, false).unwrap();
        assert_eq!(log(), format!("mcp add caznicos -- {exe} mcp-stdio\n"));

        std::fs::remove_file(dir.join("log")).unwrap();
        let tool = fake_tool(&dir, "remove");
        let error = connect(&tool, "gemini", &launch, true).unwrap_err();
        assert_eq!(error, "Gemini CLI kept its old entry, so nothing was added: refused");
        assert_eq!(log(), "mcp remove --scope user caznicos\n");
        std::fs::remove_dir_all(&dir).unwrap();
    }

    #[test]
    fn a_failure_carries_what_the_tool_said() {
        let dir = temp();
        let tool = dir.join("tool");
        std::fs::write(&tool, "#!/bin/sh\necho \"No MCP server named $3\" >&2\nexit 1\n").unwrap();
        std::fs::set_permissions(&tool, std::os::unix::fs::PermissionsExt::from_mode(0o755)).unwrap();
        let error = run(&tool, &["mcp".into(), "remove".into(), "caznicos".into()]).unwrap_err();
        assert_eq!(error, "No MCP server named caznicos");
        assert!(executable(&tool));
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
