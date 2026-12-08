//! Native flashing (PLAN §8.6): writes the firmware bundled under `resources/firmware/` (manifest.json plus images,
//! put there by tools/copy-firmware.mjs and compiled into the executable by build.rs) with espflash. The UI flow is shared with the web shell (§7.8).
//!
//! Every image is checked against its SHA-256 before the chip is touched. Only an ESP32-S3 with 8 MB of PSRAM is
//! accepted. The manifest has one layout per flash size (16, 8 and 4 MB, PLAN §3.6): the largest one that fits the
//! detected flash is written; a smaller chip, or one whose size cannot be read, is refused. Progress goes to the webview as `FlashProgress`
//! (app/src/platform.ts).

use std::collections::HashMap;
#[cfg(test)]
use std::fs;
#[cfg(test)]
use std::path::Path;

use espflash::connection::{Connection, ResetAfterOperation, ResetBeforeOperation};
use espflash::flasher::Flasher;
use espflash::image_format::Segment;
use espflash::target::efuse::esp32s3 as efuse;
use espflash::target::{Chip, ProgressCallbacks};
use serde::{Deserialize, Serialize};
use serialport::{SerialPortType, UsbPortInfo};
use sha2::{Digest, Sha256};
use tauri::State;
use tauri::ipc::Channel;

use crate::transport::{Links, serial};

const MIB: u32 = 1024 * 1024;

mod embedded {
    include!(concat!(env!("OUT_DIR"), "/embedded_firmware.rs"));
}

/// Where the firmware files are read from: compiled into the app, or a folder (tests).
pub trait Files {
    fn read(&self, name: &str) -> Option<Vec<u8>>;
}

/// The firmware compiled into the executable (build.rs).
pub struct Embedded;

impl Files for Embedded {
    fn read(&self, name: &str) -> Option<Vec<u8>> {
        embedded::FILES.iter().find(|(n, _)| *n == name).map(|(_, data)| data.to_vec())
    }
}

#[cfg(test)]
impl Files for Path {
    fn read(&self, name: &str) -> Option<Vec<u8>> {
        fs::read(self.join(name)).ok()
    }
}

/// firmware/manifest.json (PLAN §7.8).
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct Manifest {
    pub version: String,
    pub chip: String,
    /// Largest first; each with its own bootloader and partition table, the app shared.
    pub layouts: Vec<Layout>,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Layout {
    pub flash_mb: u32,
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

    fn saying(stage: &'static str, fraction: f32, message: &str) -> Self {
        Self { stage, fraction, message: Some(message.to_string()) }
    }
}

/// The bundled firmware, or null when the app was built without one.
#[tauri::command]
pub fn flash_manifest() -> Option<Manifest> {
    read_manifest(&Embedded).ok()
}

/// Flashes the bundled firmware to `port` (or to the only board plugged in).
#[tauri::command]
pub async fn flash_start(
    port: Option<String>,
    erase: bool,
    on_progress: Channel<Progress>,
    links: State<'_, Links>,
) -> Result<(), String> {
    let manifest = read_manifest(&Embedded).map_err(|_| "No firmware is bundled with this app.".to_string())?;
    let layouts = load_layouts(&Embedded, &manifest)?;
    let port = board_port(port, serial::list()?)?;
    // The port must be free: close a session that still holds it.
    links.release_port(&port).await;
    tauri::async_runtime::spawn_blocking(move || {
        let report = |p: Progress| {
            let _ = on_progress.send(p);
        };
        write_firmware(&port, &layouts, erase, &report)
    })
    .await
    .map_err(|e| format!("Flashing stopped unexpectedly: {e}"))?
}

pub fn read_manifest<F: Files + ?Sized>(files: &F) -> Result<Manifest, String> {
    let bytes = files.read("manifest.json").ok_or("manifest.json is missing")?;
    let text = String::from_utf8(bytes).map_err(|e| e.to_string())?;
    let manifest: Manifest = serde_json::from_str(&text).map_err(|e| e.to_string())?;
    if manifest.chip != "esp32s3" {
        return Err(format!("The bundled firmware is for {}, not the ESP32-S3", manifest.chip));
    }
    if manifest.layouts.is_empty() {
        return Err("The bundled firmware has no layouts".into());
    }
    Ok(manifest)
}

/// An image of the bundled firmware, checked and ready to write.
pub struct Image {
    pub offset: u32,
    pub data: Vec<u8>,
}

/// The images of one flash size, checked and ready to write.
pub struct LoadedLayout {
    pub flash_mb: u32,
    pub images: Vec<Image>,
}

/// Reads every image of every layout and checks its SHA-256 against the manifest, before the chip is touched.
pub fn load_layouts<F: Files + ?Sized>(files: &F, manifest: &Manifest) -> Result<Vec<LoadedLayout>, String> {
    let mut checked: HashMap<&str, Vec<u8>> = HashMap::new();
    manifest
        .layouts
        .iter()
        .map(|layout| {
            let images = layout
                .parts
                .iter()
                .map(|part| {
                    if !checked.contains_key(part.file.as_str()) {
                        checked.insert(&part.file, load_image(files, part)?);
                    }
                    Ok(Image { offset: part.offset, data: checked[part.file.as_str()].clone() })
                })
                .collect::<Result<Vec<_>, String>>()?;
            Ok(LoadedLayout { flash_mb: layout.flash_mb, images })
        })
        .collect()
}

fn load_image<F: Files + ?Sized>(files: &F, part: &Part) -> Result<Vec<u8>, String> {
    let damaged = || format!("The bundled firmware ({}) is damaged. Reinstall the app.", part.file);
    // Without a checksum an image cannot be trusted, so it counts as damaged too.
    let expected = part.sha256.as_deref().ok_or_else(damaged)?;
    let data = files.read(&part.file).ok_or_else(damaged)?;
    if hex::encode(Sha256::digest(&data)) != expected.to_ascii_lowercase() {
        return Err(damaged());
    }
    Ok(data)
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

/// The whole run: connect, check the chip, pick the layout, optionally erase, write, reset.
fn write_firmware(port: &str, layouts: &[LoadedLayout], erase: bool, report: &dyn Fn(Progress)) -> Result<(), String> {
    report(Progress::at("connect", 0.0));
    let mut flasher = connect(port)?;

    report(Progress::at("detect", 0.0));
    let flash_bytes = check_chip(&mut flasher)?;
    let sizes: Vec<u32> = layouts.iter().map(|layout| layout.flash_mb).collect();
    let layout = &layouts[pick_layout(&sizes, flash_bytes)?];
    let note = flash_note(flash_bytes.unwrap_or_default(), layout.flash_mb);
    report(Progress::saying("detect", 1.0, &note));

    if erase {
        report(Progress::saying("erase", 0.0, &note));
        flasher.erase_flash().map_err(|e| format!("Erasing failed: {e}"))?;
        report(Progress::saying("erase", 1.0, &note));
    }

    let images = &layout.images;
    let segments: Vec<Segment<'_>> = images.iter().map(|image| Segment::new(image.offset, &image.data)).collect();
    let mut progress = WriteProgress::new(images.iter().map(|image| image.data.len()).collect(), &note, report);
    report(Progress::at("write", 0.0));
    // Writes, verifies and then hard-resets the chip (ResetAfterOperation::HardReset).
    flasher
        .write_bins_to_flash(&segments, &mut progress)
        .map_err(|e| format!("Writing failed: {e}. Disconnect and reconnect the board, then try again."))?;

    report(Progress::saying("reset", 1.0, &note));
    report(Progress::saying("done", 1.0, &note));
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

/// Refuses anything but an ESP32-S3 with 8 MB of PSRAM and returns its flash size in bytes, if the chip tells it.
fn check_chip(flasher: &mut Flasher) -> Result<Option<u32>, String> {
    let chip = flasher.chip();
    if chip != Chip::Esp32s3 {
        return Err(format!("CaznicOS needs an ESP32-S3; this board has an {chip}."));
    }
    let read = |flasher: &mut Flasher, field| {
        chip.read_efuse_le::<u32>(flasher.connection(), field)
            .map_err(|e| format!("Could not read the PSRAM size: {e}"))
    };
    let capacity = (read(flasher, efuse::PSRAM_CAP_3)? << 2) | read(flasher, efuse::PSRAM_CAP)?;
    check_psram(capacity)?;
    let size = flasher.flash_detect().map_err(|e| format!("Could not read the flash size: {e}"))?;
    Ok(size.map(|s| s.size()))
}

/// The firmware needs 8 MB of octal PSRAM (PLAN §3.6) and stops at boot without it. `capacity` is the ESP32-S3's
/// eFuse PSRAM_CAP with its high bit, as esptool reads it: 1 is the 8 MB octal PSRAM in the package of R8 and R8V
/// modules; 0 none, 2 is 2 MB quad (R2), 3 is 16 MB, 4 is 4 MB. PSRAM outside the package is not recorded in eFuse and
/// counts as none.
fn check_psram(capacity: u32) -> Result<(), String> {
    if capacity == 1 { Ok(()) } else { Err(NO_PSRAM.into()) }
}

const NO_PSRAM: &str =
    "This board has no 8 MB PSRAM. CaznicOS needs an ESP32-S3 module with 8 MB of octal PSRAM, such as N8R8 or N16R8.";

/// The index of the largest layout (sizes in MB) that fits the flash. An unknown size is refused like a small one: a
/// layout larger than the chip would not boot.
fn pick_layout(sizes_mb: &[u32], flash_bytes: Option<u32>) -> Result<usize, String> {
    let bytes =
        flash_bytes.ok_or("The flash size of this board could not be read, so CaznicOS cannot pick its layout.")?;
    let fits = sizes_mb.iter().enumerate().filter(|(_, mb)| u64::from(**mb) * u64::from(MIB) <= u64::from(bytes));
    if let Some((index, _)) = fits.max_by_key(|(_, mb)| **mb) {
        return Ok(index);
    }
    let smallest = sizes_mb.iter().min().copied().unwrap_or_default();
    Err(format!("CaznicOS needs at least {smallest} MB of flash; this board has {}.", megabytes(bytes)))
}

/// "8 MB flash", or "32 MB flash, CaznicOS uses 16 MB" on a chip larger than the largest layout.
fn flash_note(flash_bytes: u32, layout_mb: u32) -> String {
    if u64::from(layout_mb) * u64::from(MIB) < u64::from(flash_bytes) {
        format!("{} flash, CaznicOS uses {layout_mb} MB", megabytes(flash_bytes))
    } else {
        format!("{} flash", megabytes(flash_bytes))
    }
}

fn megabytes(bytes: u32) -> String {
    if bytes.is_multiple_of(MIB) { format!("{} MB", bytes / MIB) } else { format!("{} kB", bytes / 1024) }
}

/// Turns espflash's per-image callbacks into one 0..1 fraction, weighted by image size.
struct WriteProgress<'a> {
    sizes: Vec<usize>,
    image: usize,
    total: usize,
    note: &'a str,
    report: &'a dyn Fn(Progress),
}

impl<'a> WriteProgress<'a> {
    fn new(sizes: Vec<usize>, note: &'a str, report: &'a dyn Fn(Progress)) -> Self {
        Self { sizes, image: 0, total: 0, note, report }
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
        (self.report)(Progress::saying("write", self.fraction(current), self.note));
    }

    fn verifying(&mut self) {
        (self.report)(Progress::saying("verify", self.fraction(self.total), self.note));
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

    fn part(file: &str, offset: u32, data: &[u8], sha256: Option<String>) -> Part {
        Part {
            file: file.into(),
            offset,
            size: Some(data.len() as u64),
            sha256: Some(sha256.unwrap_or_else(|| sha(data))),
        }
    }

    /// Two layouts as copy-firmware.mjs writes them: a bootloader each, one shared app.
    fn bundle(dir: &Path, sha_of_8mb_boot: Option<String>) -> Manifest {
        fs::create_dir_all(dir.join("1.0.0/16mb")).unwrap();
        fs::create_dir_all(dir.join("1.0.0/8mb")).unwrap();
        fs::write(dir.join("1.0.0/16mb/bootloader.bin"), [1, 2, 3]).unwrap();
        fs::write(dir.join("1.0.0/8mb/bootloader.bin"), [1, 2, 8]).unwrap();
        fs::write(dir.join("1.0.0/caznicos.bin"), [4, 5, 6, 7]).unwrap();
        let app = part("1.0.0/caznicos.bin", 0x20000, &[4, 5, 6, 7], None);
        let manifest = Manifest {
            version: "1.0.0".into(),
            chip: "esp32s3".into(),
            layouts: vec![
                Layout {
                    flash_mb: 16,
                    parts: vec![part("1.0.0/16mb/bootloader.bin", 0, &[1, 2, 3], None), app.clone()],
                },
                Layout {
                    flash_mb: 8,
                    parts: vec![part("1.0.0/8mb/bootloader.bin", 0, &[1, 2, 8], sha_of_8mb_boot), app],
                },
            ],
        };
        fs::write(dir.join("manifest.json"), serde_json::to_string(&manifest).unwrap()).unwrap();
        manifest
    }

    #[test]
    fn loads_checked_images_of_every_layout_in_manifest_order() {
        let dir = tempfile::tempdir().unwrap();
        bundle(dir.path(), None);
        let manifest = read_manifest(dir.path()).unwrap();
        let layouts = load_layouts(dir.path(), &manifest).unwrap();
        assert_eq!(layouts.iter().map(|l| l.flash_mb).collect::<Vec<_>>(), [16, 8]);
        assert_eq!(layouts[1].images.iter().map(|i| i.offset).collect::<Vec<_>>(), [0, 0x20000]);
        assert_eq!(layouts[1].images[0].data, [1, 2, 8]);
        assert_eq!(layouts[1].images[1].data, [4, 5, 6, 7]);
    }

    #[test]
    fn the_embedded_firmware_is_whole_when_one_is_bundled() {
        if embedded::FILES.is_empty() {
            return; // a checkout without tools/copy-firmware.mjs run: the app says no firmware is bundled
        }
        let manifest = read_manifest(&Embedded).unwrap();
        let layouts = load_layouts(&Embedded, &manifest).unwrap();
        assert_eq!(layouts.len(), manifest.layouts.len());
    }

    #[test]
    fn reads_the_manifest_copy_firmware_writes() {
        let text = r#"{"version":"0.1.0","chip":"esp32s3","layouts":[{"flashMb":4,"parts":[
            {"file":"0.1.0/4mb/bootloader.bin","offset":0,"size":3,"sha256":"ab"}]}]}"#;
        let manifest: Manifest = serde_json::from_str(text).unwrap();
        assert_eq!(manifest.layouts[0].flash_mb, 4);
        assert!(serde_json::to_string(&manifest).unwrap().contains("\"flashMb\":4"));
    }

    #[test]
    fn refuses_a_damaged_image_of_any_layout() {
        let dir = tempfile::tempdir().unwrap();
        let manifest = bundle(dir.path(), Some("00".repeat(32)));
        let error = load_layouts(dir.path(), &manifest).err().unwrap();
        assert!(error.contains("8mb/bootloader.bin") && error.contains("damaged"), "{error}");
    }

    #[test]
    fn refuses_an_image_without_a_checksum() {
        let dir = tempfile::tempdir().unwrap();
        let mut manifest = bundle(dir.path(), None);
        manifest.layouts[0].parts[1].sha256 = None;
        let error = load_layouts(dir.path(), &manifest).err().unwrap();
        assert!(error.contains("caznicos.bin"), "{error}");
    }

    #[test]
    fn refuses_a_manifest_without_layouts() {
        let dir = tempfile::tempdir().unwrap();
        fs::write(dir.path().join("manifest.json"), r#"{"version":"0.9.0","chip":"esp32s3","layouts":[]}"#).unwrap();
        assert!(read_manifest(dir.path()).is_err());
        fs::write(dir.path().join("manifest.json"), r#"{"version":"0.9.0","chip":"esp32s3","parts":[]}"#).unwrap();
        assert!(read_manifest(dir.path()).is_err());
    }

    #[test]
    fn picks_the_largest_layout_that_fits() {
        let sizes = [16, 8, 4];
        assert_eq!(pick_layout(&sizes, Some(16 * MIB)), Ok(0));
        assert_eq!(pick_layout(&sizes, Some(32 * MIB)), Ok(0));
        assert_eq!(pick_layout(&sizes, Some(8 * MIB)), Ok(1));
        assert_eq!(pick_layout(&sizes, Some(4 * MIB)), Ok(2));
        assert_eq!(pick_layout(&[4, 8, 16], Some(12 * MIB)), Ok(1));
    }

    #[test]
    fn refuses_unknown_or_small_flash() {
        let sizes = [16, 8, 4];
        assert!(pick_layout(&sizes, None).unwrap_err().contains("could not be read"));
        let error = pick_layout(&sizes, Some(2 * MIB)).unwrap_err();
        assert!(error.contains("at least 4 MB") && error.contains("has 2 MB"), "{error}");
    }

    #[test]
    fn accepts_only_8_mb_of_psram_in_the_package() {
        assert_eq!(check_psram(1), Ok(()));
        for capacity in [0, 2, 3, 4, 5] {
            assert_eq!(check_psram(capacity), Err(NO_PSRAM.to_owned()), "{capacity}");
        }
        assert!(NO_PSRAM.contains("N8R8"));
    }

    #[test]
    fn reads_the_psram_capacity_from_the_s3_efuse() {
        // Block 1, word 4, bits 3-4, and the high bit in word 5, bit 19 (esptool's get_psram_cap).
        let (low, high) = (efuse::PSRAM_CAP, efuse::PSRAM_CAP_3);
        assert_eq!((low.block, low.bit_start, low.bit_count), (1, 4 * 32 + 3, 2));
        assert_eq!((high.block, high.bit_start, high.bit_count), (1, 5 * 32 + 19, 1));
    }

    #[test]
    fn says_which_flash_it_found() {
        assert_eq!(flash_note(8 * MIB, 8), "8 MB flash");
        assert_eq!(flash_note(32 * MIB, 16), "32 MB flash, CaznicOS uses 16 MB");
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
        let mut progress = WriteProgress::new(vec![1000, 3000], "8 MB flash", &report);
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
