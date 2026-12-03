//! Native flashing (PLAN §8.6): writes the firmware bundled under `resources/firmware/` (manifest.json plus images,
//! put there by tools/copy-firmware.mjs) with espflash. The UI flow is shared with the web shell (§7.8).
//!
//! Every image is checked against its SHA-256 before the chip is touched. Only an ESP32-S3 with at least 16 MB of
//! flash is accepted. Progress goes to the webview as `FlashProgress` (app/src/platform.ts).

use std::fs;
use std::path::{Path, PathBuf};

use espflash::connection::{Connection, ResetAfterOperation, ResetBeforeOperation};
use espflash::flasher::Flasher;
use espflash::image_format::Segment;
use espflash::target::{Chip, ProgressCallbacks};
use serde::{Deserialize, Serialize};
use serialport::{SerialPortType, UsbPortInfo};
use sha2::{Digest, Sha256};
use tauri::ipc::Channel;
use tauri::path::BaseDirectory;
use tauri::{AppHandle, Manager, State};

use crate::transport::{Links, serial};

const MIN_FLASH_BYTES: u32 = 16 * 1024 * 1024;
const FIRMWARE_DIR: &str = "resources/firmware";

/// firmware/manifest.json (PLAN §7.8).
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct Manifest {
    pub version: String,
    pub chip: String,
    pub parts: Vec<Part>,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct Part {
    pub file: String,
    pub offset: u32,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub size: Option<u64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub sha256: Option<String>,
}

/// One progress report; `fraction` is 0..1 within `stage`.
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct Progress {
    pub stage: &'static str,
    pub fraction: f32,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub message: Option<String>,
}

impl Progress {
    fn at(stage: &'static str, fraction: f32) -> Self {
        Self { stage, fraction, message: None }
    }
}

/// The bundled firmware, or null when the app was built without one.
#[tauri::command]
pub fn flash_manifest(app: AppHandle) -> Option<Manifest> {
    let dir = firmware_dir(&app)?;
    read_manifest(&dir).ok()
}

/// Flashes the bundled firmware to `port` (or to the only board plugged in).
#[tauri::command]
pub async fn flash_start(
    app: AppHandle,
    port: Option<String>,
    erase: bool,
    on_progress: Channel<Progress>,
    links: State<'_, Links>,
) -> Result<(), String> {
    let dir = firmware_dir(&app).ok_or("No firmware is bundled with this app.")?;
    let manifest = read_manifest(&dir).map_err(|_| "No firmware is bundled with this app.".to_string())?;
    let images = load_images(&dir, &manifest)?;
    let port = board_port(port, serial::list()?)?;
    // The port must be free: close a session that still holds it.
    links.release_port(&port).await;
    tauri::async_runtime::spawn_blocking(move || {
        let report = |p: Progress| {
            let _ = on_progress.send(p);
        };
        write_firmware(&port, &images, erase, &report)
    })
    .await
    .map_err(|e| format!("Flashing stopped unexpectedly: {e}"))?
}

fn firmware_dir(app: &AppHandle) -> Option<PathBuf> {
    app.path().resolve(FIRMWARE_DIR, BaseDirectory::Resource).ok()
}

pub fn read_manifest(dir: &Path) -> Result<Manifest, String> {
    let text = fs::read_to_string(dir.join("manifest.json")).map_err(|e| e.to_string())?;
    let manifest: Manifest = serde_json::from_str(&text).map_err(|e| e.to_string())?;
    if manifest.chip != "esp32s3" {
        return Err(format!("The bundled firmware is for {}, not the ESP32-S3", manifest.chip));
    }
    Ok(manifest)
}

/// An image read from disk, checked and ready to write.
pub struct Image {
    pub offset: u32,
    pub data: Vec<u8>,
}

/// Reads every image and checks its SHA-256 against the manifest.
pub fn load_images(dir: &Path, manifest: &Manifest) -> Result<Vec<Image>, String> {
    manifest
        .parts
        .iter()
        .map(|part| {
            let damaged = || format!("The bundled firmware ({}) is damaged. Reinstall the app.", part.file);
            // Without a checksum an image cannot be trusted, so it counts as damaged too.
            let expected = part.sha256.as_deref().ok_or_else(damaged)?;
            let data = fs::read(dir.join(&part.file)).map_err(|_| damaged())?;
            if hex::encode(Sha256::digest(&data)) != expected.to_ascii_lowercase() {
                return Err(damaged());
            }
            Ok(Image { offset: part.offset, data })
        })
        .collect()
}

/// The port to flash. A requested port must be one of the listed Espressif boards, so no caller (an AI over MCP
/// included) can make espflash toggle the lines of some other serial device. Without one, the only board plugged in.
pub fn board_port(requested: Option<String>, mut boards: Vec<crate::transport::DeviceHint>) -> Result<String, String> {
    if let Some(port) = requested {
        return if boards.iter().any(|b| b.id == port) {
            Ok(port)
        } else {
            Err(format!("{port} is not a connected ESP32-S3 board. Search again and pick it from the list."))
        };
    }
    match boards.len() {
        0 => Err("No board found. Connect it over USB; if it still does not show up, follow the steps below.".into()),
        1 => Ok(boards.remove(0).id),
        _ => Err("Several boards are connected. Unplug all but one, then try again.".into()),
    }
}

/// The whole run: connect, check the chip, optionally erase, write, reset.
fn write_firmware(port: &str, images: &[Image], erase: bool, report: &dyn Fn(Progress)) -> Result<(), String> {
    report(Progress::at("connect", 0.0));
    let mut flasher = connect(port)?;

    report(Progress::at("detect", 0.0));
    check_chip(&mut flasher)?;

    if erase {
        report(Progress::at("erase", 0.0));
        flasher.erase_flash().map_err(|e| format!("Erasing failed: {e}"))?;
        report(Progress::at("erase", 1.0));
    }

    let segments: Vec<Segment<'_>> = images.iter().map(|image| Segment::new(image.offset, &image.data)).collect();
    let mut progress = WriteProgress::new(images.iter().map(|image| image.data.len()).collect(), report);
    report(Progress::at("write", 0.0));
    // Writes, verifies and then hard-resets the chip (ResetAfterOperation::HardReset).
    flasher
        .write_bins_to_flash(&segments, &mut progress)
        .map_err(|e| format!("Writing failed: {e}. Disconnect and reconnect the board, then try again."))?;

    report(Progress::at("reset", 1.0));
    report(Progress::at("done", 1.0));
    Ok(())
}

fn connect(port: &str) -> Result<Flasher, String> {
    let not_found = |detail: String| {
        format!(
            "Could not reach the chip's bootloader ({detail}). Put the board in download mode (steps below) and try again."
        )
    };
    let serial = serialport::new(port, 115_200)
        .flow_control(serialport::FlowControl::None)
        .open_native()
        .map_err(|e| not_found(e.to_string()))?;
    let connection = Connection::new(
        serial,
        usb_info(port),
        ResetAfterOperation::HardReset,
        ResetBeforeOperation::DefaultReset,
        115_200,
    );
    Flasher::connect(connection, true, true, false, None, None).map_err(|e| not_found(e.to_string()))
}

/// espflash picks the reset sequence from the USB IDs (USB-Serial-JTAG needs its own).
fn usb_info(port: &str) -> UsbPortInfo {
    let found = serialport::available_ports().ok().and_then(|ports| {
        ports.into_iter().find(|p| p.port_name == port).and_then(|p| match p.port_type {
            SerialPortType::UsbPort(info) => Some(info),
            _ => None,
        })
    });
    found.unwrap_or(UsbPortInfo {
        vid: serial::ESPRESSIF_VID,
        pid: serial::USB_JTAG_PID,
        serial_number: None,
        manufacturer: None,
        product: None,
    })
}

fn check_chip(flasher: &mut Flasher) -> Result<(), String> {
    let chip = flasher.chip();
    if chip != Chip::Esp32s3 {
        return Err(format!("CaznicOS needs an ESP32-S3; this board has an {chip}."));
    }
    let size = flasher.flash_detect().map_err(|e| format!("Could not read the flash size: {e}"))?;
    check_flash_size(size.map(|s| s.size()))
}

/// An unknown size is refused like a small one: a 16 MB layout written to a smaller chip would corrupt it.
fn check_flash_size(bytes: Option<u32>) -> Result<(), String> {
    match bytes {
        None => Err("The flash size of this board could not be read. CaznicOS needs 16 MB.".into()),
        Some(bytes) if bytes < MIN_FLASH_BYTES => {
            Err(format!("CaznicOS needs 16 MB of flash; this board has {} MB.", bytes / (1024 * 1024)))
        }
        Some(_) => Ok(()),
    }
}

/// Turns espflash's per-image callbacks into one 0..1 fraction, weighted by image size.
struct WriteProgress<'a> {
    sizes: Vec<usize>,
    image: usize,
    total: usize,
    report: &'a dyn Fn(Progress),
}

impl<'a> WriteProgress<'a> {
    fn new(sizes: Vec<usize>, report: &'a dyn Fn(Progress)) -> Self {
        Self { sizes, image: 0, total: 0, report }
    }

    /// Overall fraction when `current` of `total` steps of the current image are done.
    fn fraction(&self, current: usize) -> f32 {
        let all: usize = self.sizes.iter().sum::<usize>().max(1);
        let before: usize = self.sizes.iter().take(self.image).sum();
        let this = self.sizes.get(self.image).copied().unwrap_or(0);
        let within = if self.total == 0 { 0.0 } else { current.min(self.total) as f64 / self.total as f64 };
        ((before as f64 + this as f64 * within) / all as f64) as f32
    }
}

impl ProgressCallbacks for WriteProgress<'_> {
    fn init(&mut self, _addr: u32, total: usize) {
        self.total = total;
    }

    fn update(&mut self, current: usize) {
        (self.report)(Progress::at("write", self.fraction(current)));
    }

    fn verifying(&mut self) {
        (self.report)(Progress::at("verify", self.fraction(self.total)));
    }

    fn finish(&mut self, _skipped: bool) {
        self.image += 1;
        self.total = 0;
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::cell::RefCell;

    fn sha(data: &[u8]) -> String {
        hex::encode(Sha256::digest(data))
    }

    fn bundle(dir: &Path, sha_of_boot: Option<String>) -> Manifest {
        fs::create_dir_all(dir.join("1.0.0")).unwrap();
        fs::write(dir.join("1.0.0/bootloader.bin"), [1, 2, 3]).unwrap();
        fs::write(dir.join("1.0.0/caznicos.bin"), [4, 5, 6, 7]).unwrap();
        let manifest = Manifest {
            version: "1.0.0".into(),
            chip: "esp32s3".into(),
            parts: vec![
                Part {
                    file: "1.0.0/bootloader.bin".into(),
                    offset: 0,
                    size: Some(3),
                    sha256: Some(sha_of_boot.unwrap_or_else(|| sha(&[1, 2, 3]))),
                },
                Part {
                    file: "1.0.0/caznicos.bin".into(),
                    offset: 0x20000,
                    size: Some(4),
                    sha256: Some(sha(&[4, 5, 6, 7])),
                },
            ],
        };
        fs::write(dir.join("manifest.json"), serde_json::to_string(&manifest).unwrap()).unwrap();
        manifest
    }

    #[test]
    fn loads_checked_images_in_manifest_order() {
        let dir = tempfile::tempdir().unwrap();
        bundle(dir.path(), None);
        let manifest = read_manifest(dir.path()).unwrap();
        let images = load_images(dir.path(), &manifest).unwrap();
        assert_eq!(images.iter().map(|i| i.offset).collect::<Vec<_>>(), [0, 0x20000]);
        assert_eq!(images[1].data, [4, 5, 6, 7]);
    }

    #[test]
    fn refuses_a_damaged_image() {
        let dir = tempfile::tempdir().unwrap();
        let manifest = bundle(dir.path(), Some("00".repeat(32)));
        let error = load_images(dir.path(), &manifest).err().unwrap();
        assert!(error.contains("damaged"), "{error}");
    }

    #[test]
    fn refuses_an_image_without_a_checksum() {
        let dir = tempfile::tempdir().unwrap();
        let mut manifest = bundle(dir.path(), None);
        manifest.parts[1].sha256 = None;
        let error = load_images(dir.path(), &manifest).err().unwrap();
        assert!(error.contains("caznicos.bin"), "{error}");
    }

    #[test]
    fn refuses_unknown_or_small_flash() {
        assert!(check_flash_size(None).is_err());
        assert!(check_flash_size(Some(4 * 1024 * 1024)).is_err());
        assert!(check_flash_size(Some(16 * 1024 * 1024)).is_ok());
    }

    #[test]
    fn flashes_only_listed_boards() {
        let board = |id: &str| crate::transport::DeviceHint {
            id: id.into(),
            label: "ESP32-S3".into(),
            detail: None,
            rssi: None,
        };
        let listed = vec![board("/dev/cu.usbmodem1101")];
        assert_eq!(board_port(Some("/dev/cu.usbmodem1101".into()), listed.clone()).unwrap(), "/dev/cu.usbmodem1101");
        assert!(board_port(Some("/dev/cu.Bluetooth-Incoming-Port".into()), listed.clone()).is_err());
        assert_eq!(board_port(None, listed).unwrap(), "/dev/cu.usbmodem1101");
        assert!(board_port(None, vec![board("a"), board("b")]).is_err());
        assert!(board_port(None, vec![]).is_err());
    }

    #[test]
    fn refuses_firmware_for_another_chip() {
        let dir = tempfile::tempdir().unwrap();
        let mut manifest = bundle(dir.path(), None);
        manifest.chip = "esp32c3".into();
        fs::write(dir.path().join("manifest.json"), serde_json::to_string(&manifest).unwrap()).unwrap();
        assert!(read_manifest(dir.path()).is_err());
    }

    #[test]
    fn reports_one_rising_fraction_across_images() {
        let seen = RefCell::new(Vec::new());
        let report = |p: Progress| seen.borrow_mut().push((p.stage, p.fraction));
        let mut progress = WriteProgress::new(vec![1000, 3000], &report);
        progress.init(0, 10);
        progress.update(5);
        progress.update(10);
        progress.verifying();
        progress.finish(false);
        progress.init(0x20000, 4);
        progress.update(2);
        progress.update(4);
        let fractions: Vec<f32> = seen.borrow().iter().map(|(_, f)| *f).collect();
        assert_eq!(fractions, [0.125, 0.25, 0.25, 0.625, 1.0]);
        assert_eq!(seen.borrow()[2].0, "verify");
    }
}
