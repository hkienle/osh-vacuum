//! The CaznicOS desktop binary. Without arguments it starts the app; `caznicos mcp-stdio` runs the stdio ↔ HTTP proxy
//! for MCP clients that can only launch local commands (PLAN §8.3).

// No console window next to the app on Windows release builds. Redirected stdio (the MCP proxy) still works.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

fn main() {
    if std::env::args().nth(1).as_deref() == Some(caznicos_lib::mcp::STDIO_COMMAND) {
        std::process::exit(caznicos_lib::mcp::stdio::run());
    }
    caznicos_lib::run();
}
