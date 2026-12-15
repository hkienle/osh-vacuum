//! The Claude extension (`.mcpb`, MCPB manifest 0.3) that connects Claude Desktop: server type `binary`, whose
//! command is this app's binary as the stdio proxy, by its absolute path. Claude shows its own install dialog when the
//! file is opened with it; CaznicOS writes nothing into Claude's settings.
//!
//! Claude replaces an installed extension only for a higher version (an equal name and version opens only the
//! installed extension's page), so the extension's version is above every installed one of the same name
//! (`bundle_version`). Nothing else reads that number.

use std::io::Write as _;

use serde_json::{Value, json};
use zip::write::SimpleFileOptions;

use super::install::Launch;

/// Claude Desktop's bundle id on macOS, for `open -b`.
pub const CLAUDE_BUNDLE_ID: &str = "com.anthropic.claudefordesktop";
const ICON: &[u8] = include_bytes!("../../icons/128x128@2x.png");

/// The file name in the app's cache folder; Claude copies the extension when installing it.
pub fn file_name(launch: &Launch) -> &'static str {
    if launch.is_dev() { "CaznicOS dev.mcpb" } else { "CaznicOS.mcpb" }
}

fn platform() -> &'static str {
    if cfg!(target_os = "windows") {
        "win32"
    } else if cfg!(target_os = "linux") {
        "linux"
    } else {
        "darwin"
    }
}

/// `manifest.json`: Claude runs `mcp_config.command` as it is, so the proxy in the installed app (a copy inside the
/// extension would need its own signature and execute bit after Claude unpacks it).
pub fn manifest(launch: &Launch, version: &str) -> Value {
    json!({
        "manifest_version": "0.3",
        "name": launch.name,
        "display_name": if launch.is_dev() { "caznic connect (dev)" } else { "caznic connect" },
        "version": version,
        "description": "Set up and control a caznic vacuum in caznic connect: devices, live values, configurations, drivers and CaznicOS firmware.",
        "long_description": "Connects Claude to caznic connect on this computer. caznic connect has to be installed; when it is closed, Claude starts it. Every change shows up in the app, and its STOP button always wins.",
        "author": { "name": "caznic" },
        "icon": "icon.png",
        "server": {
            "type": "binary",
            "entry_point": launch.command(),
            "mcp_config": { "command": launch.command(), "args": launch.args() }
        },
        "tools_generated": true,
        "compatibility": { "platforms": [platform()] }
    })
}

/// The `.mcpb` archive (a zip): the manifest and the icon, nothing to run.
pub fn bundle(launch: &Launch, version: &str) -> Result<Vec<u8>, String> {
    let mut zip = zip::ZipWriter::new(std::io::Cursor::new(Vec::new()));
    // Stored: the manifest is small and the icon a PNG, already compressed.
    let options = SimpleFileOptions::default().compression_method(zip::CompressionMethod::Stored);
    let manifest = serde_json::to_vec_pretty(&manifest(launch, version)).map_err(|e| e.to_string())?;
    for (name, data) in [("manifest.json", manifest.as_slice()), ("icon.png", ICON)] {
        zip.start_file(name, options).map_err(|e| format!("Could not write the Claude extension: {e}"))?;
        zip.write_all(data).map_err(|e| format!("Could not write the Claude extension: {e}"))?;
    }
    Ok(zip.finish().map_err(|e| format!("Could not write the Claude extension: {e}"))?.into_inner())
}

/// The extension's version: the app's when it is above every installed one, otherwise the highest installed one's
/// `major.minor.(patch + 1)`. Installed versions are read leniently (`numbers`), as Claude may; one without a number
/// is passed over.
pub fn bundle_version(app: [u64; 3], installed: &[String]) -> String {
    let [major, minor, patch] = installed.iter().filter_map(|text| numbers(text)).fold(app, |version, other| {
        if other >= version { [other[0], other[1], other[2].saturating_add(1)] } else { version }
    });
    format!("{major}.{minor}.{patch}")
}

/// The first one to three numbers in `text` joined by dots (`v0.8`, `0.8.1-beta`, `0.8.1.4`); missing ones are 0.
fn numbers(text: &str) -> Option<[u64; 3]> {
    let start = text.find(|c: char| c.is_ascii_digit())?;
    let mut found = [0; 3];
    for (slot, part) in found.iter_mut().zip(text[start..].split('.')) {
        let digits: String = part.chars().take_while(char::is_ascii_digit).collect();
        let Ok(number) = digits.parse() else { break };
        *slot = number;
        if digits.len() < part.len() {
            break;
        }
    }
    Some(found)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::mcp::install::tests::launch;
    use crate::mcp::install::{Launch, entry_name};
    use std::io::Read as _;

    fn entry(bytes: &[u8], name: &str) -> Vec<u8> {
        let mut zip = zip::ZipArchive::new(std::io::Cursor::new(bytes)).unwrap();
        let mut data = Vec::new();
        zip.by_name(name).unwrap().read_to_end(&mut data).unwrap();
        data
    }

    #[test]
    fn the_extension_starts_the_apps_own_binary_as_the_stdio_proxy() {
        let launch = launch();
        let bytes = bundle(&launch, "0.1.1").unwrap();
        let manifest: Value = serde_json::from_slice(&entry(&bytes, "manifest.json")).unwrap();
        assert_eq!(manifest["manifest_version"], "0.3");
        assert_eq!(
            (manifest["name"].as_str(), manifest["display_name"].as_str()),
            (Some("caznicos"), Some("caznic connect"))
        );
        assert_eq!(manifest["version"], "0.1.1");
        assert_eq!(manifest["server"]["type"], "binary");
        assert_eq!(manifest["server"]["entry_point"], launch.command());
        assert_eq!(manifest["server"]["mcp_config"], json!({ "command": launch.command(), "args": ["mcp-stdio"] }));
        assert_eq!(entry(&bytes, "icon.png"), ICON);
        // Nothing to run inside: Claude starts the app's binary.
        assert_eq!(zip::ZipArchive::new(std::io::Cursor::new(&bytes)).unwrap().len(), 2);
    }

    #[test]
    fn a_debug_builds_extension_never_replaces_the_apps() {
        let dev = Launch { name: entry_name(true).into(), ..launch() };
        let manifest = manifest(&dev, "0.1.0");
        assert_eq!(
            (manifest["name"].as_str(), manifest["display_name"].as_str()),
            (Some("caznicos-dev"), Some("caznic connect (dev)"))
        );
        assert_eq!(file_name(&dev), "CaznicOS dev.mcpb");
    }

    #[test]
    fn the_version_is_above_every_installed_one_or_claude_does_not_replace_it() {
        let version = |installed: &[&str]| {
            bundle_version([0, 1, 0], &installed.iter().map(|v| v.to_string()).collect::<Vec<_>>())
        };
        assert_eq!(version(&[]), "0.1.0");
        assert_eq!(version(&["0.0.9"]), "0.1.0");
        assert_eq!(version(&["0.1.0"]), "0.1.1");
        assert_eq!(version(&["0.1.0-beta.2"]), "0.1.1");
        assert_eq!(version(&["0.1.3", "0.1.0", "latest"]), "0.1.4");
        assert_eq!(version(&["v0.2"]), "0.2.1");
        assert_eq!(version(&["0.1.0.7"]), "0.1.1");
        assert_eq!(numbers("1.2abc.3"), Some([1, 2, 0]));
        assert_eq!(numbers("x"), None);
    }
}
