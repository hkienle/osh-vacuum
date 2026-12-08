//! Tauri's build step, and the firmware the app flashes compiled into the executable: every file under
//! `resources/firmware/` (written by tools/copy-firmware.mjs) becomes an entry of `FILES` in `embedded_firmware.rs`, so
//! the app is one file that needs nothing beside it (the Windows .exe runs without an installer).

use std::fs;
use std::path::{Path, PathBuf};

fn main() {
    embed_firmware();
    tauri_build::build()
}

fn embed_firmware() {
    let root = PathBuf::from(std::env::var("CARGO_MANIFEST_DIR").unwrap()).join("resources/firmware");
    println!("cargo:rerun-if-changed={}", root.display());
    let mut files = Vec::new();
    collect(&root, &root, &mut files);
    files.sort();
    let mut out = String::from(
        "/// The bundled firmware: (path below resources/firmware, bytes).\npub static FILES: &[(&str, &[u8])] = &[\n",
    );
    for (name, path) in &files {
        println!("cargo:rerun-if-changed={}", path.display());
        out.push_str(&format!("    ({name:?}, include_bytes!({:?})),\n", path.display().to_string()));
    }
    out.push_str("];\n");
    let dest = PathBuf::from(std::env::var("OUT_DIR").unwrap()).join("embedded_firmware.rs");
    fs::write(dest, out).unwrap();
}

/// Files below `dir` as (path relative to `root` with `/`, absolute path). A missing folder gives none: the app then
/// reports that no firmware is bundled.
fn collect(root: &Path, dir: &Path, files: &mut Vec<(String, PathBuf)>) {
    let Ok(entries) = fs::read_dir(dir) else { return };
    for entry in entries.flatten() {
        let path = entry.path();
        if path.is_dir() {
            println!("cargo:rerun-if-changed={}", path.display());
            collect(root, &path, files);
        } else if path.file_name().is_some_and(|n| n != ".DS_Store") {
            let name = path
                .strip_prefix(root)
                .unwrap()
                .components()
                .map(|c| c.as_os_str().to_string_lossy())
                .collect::<Vec<_>>()
                .join("/");
            files.push((name, path));
        }
    }
}
