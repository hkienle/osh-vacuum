//! Where the running app's MCP server listens, written to the app's data folder so `mcp-stdio` (a separate process,
//! started by an MCP client) can find it even when the default port was taken.

use std::fs;
use std::path::PathBuf;

use serde::{Deserialize, Serialize};

use crate::IDENTIFIER;

const FILE: &str = "mcp-endpoint.json";

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct Endpoint {
    pub url: String,
    pub port: u16,
}

/// The same folder as Tauri's `app_data_dir()`, computed without a running app.
fn path() -> Option<PathBuf> {
    Some(dirs::data_dir()?.join(IDENTIFIER).join(FILE))
}

pub fn write(endpoint: &Endpoint) -> Result<(), String> {
    let path = path().ok_or("No data folder")?;
    if let Some(folder) = path.parent() {
        fs::create_dir_all(folder).map_err(|e| e.to_string())?;
    }
    fs::write(&path, serde_json::to_string(endpoint).map_err(|e| e.to_string())?).map_err(|e| e.to_string())
}

pub fn read() -> Option<Endpoint> {
    serde_json::from_str(&fs::read_to_string(path()?).ok()?).ok()
}
