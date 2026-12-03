//! Bluetooth link (PLAN §6.1): the Nordic UART service, as on the web. RX (0002) takes writes from the app,
//! TX (0003) notifies what the device sends. Lines longer than one write are sent in 240-byte pieces, one line at a
//! time (the caller holds the link lock for the whole line).
//!
//! The adapter is opened once and kept: on macOS a peripheral can only be connected through the central that
//! discovered it.

use std::sync::Arc;
use std::time::Duration;

use btleplug::api::{Central as _, CentralEvent, Characteristic, Manager as _, Peripheral as _, ScanFilter, WriteType};
use btleplug::platform::{Adapter, Manager, Peripheral};
use futures::StreamExt;
use tokio::sync::OnceCell;
use tokio::task::JoinHandle;
use uuid::{Uuid, uuid};

use super::{CLOSED_BY_APP, DeviceHint, Sink};

const NUS_SERVICE: Uuid = uuid!("6e400001-b5a3-f393-e0a9-e50e24dcca9e");
const NUS_RX: Uuid = uuid!("6e400002-b5a3-f393-e0a9-e50e24dcca9e");
const NUS_TX: Uuid = uuid!("6e400003-b5a3-f393-e0a9-e50e24dcca9e");
const NAME_PREFIX: &str = "Caznic";
const SCAN_TIME: Duration = Duration::from_secs(4);
const CONNECT_TIMEOUT: Duration = Duration::from_secs(10);
/// Fits one ATT write with the MTU the firmware requests (247); the same size the web shell uses.
pub const WRITE_CHUNK: usize = 240;
const LOST: &str = "Bluetooth connection lost";

/// The computer's Bluetooth adapter, opened on first use.
#[derive(Default)]
pub struct Central {
    adapter: OnceCell<Adapter>,
}

impl Central {
    async fn adapter(&self) -> Result<&Adapter, String> {
        self.adapter
            .get_or_try_init(|| async {
                let manager = Manager::new().await.map_err(|e| bluetooth_error(&e))?;
                let adapters = manager.adapters().await.map_err(|e| bluetooth_error(&e))?;
                adapters.into_iter().next().ok_or_else(|| "This computer has no Bluetooth adapter".to_string())
            })
            .await
    }

    /// Scans for 4 s and lists Caznic devices, strongest signal first.
    pub async fn list(&self) -> Result<Vec<DeviceHint>, String> {
        let adapter = self.adapter().await?;
        // No service filter: some devices put the UART service only in the scan response, which filters can miss.
        adapter.start_scan(ScanFilter::default()).await.map_err(|e| bluetooth_error(&e))?;
        tokio::time::sleep(SCAN_TIME).await;
        let _ = adapter.stop_scan().await;
        let mut hints = Vec::new();
        for peripheral in adapter.peripherals().await.map_err(|e| bluetooth_error(&e))? {
            if let Ok(Some(props)) = peripheral.properties().await {
                let name = props.local_name.or(props.advertisement_name).unwrap_or_default();
                if is_caznic(&name, &props.services) {
                    hints.push(DeviceHint {
                        id: peripheral.id().to_string(),
                        label: name,
                        detail: None,
                        rssi: props.rssi,
                    });
                }
            }
        }
        hints.sort_by_key(|hint| std::cmp::Reverse(hint.rssi.unwrap_or(i16::MIN)));
        Ok(hints)
    }

    pub async fn open(&self, id: &str, sink: Arc<Sink>) -> Result<BleLink, String> {
        let adapter = self.adapter().await?;
        let peripheral = find(adapter, id).await?;
        tokio::time::timeout(CONNECT_TIMEOUT, peripheral.connect())
            .await
            .map_err(|_| "The device did not answer. Move closer and try again.".to_string())?
            .map_err(|e| bluetooth_error(&e))?;
        match setup(&peripheral, adapter, Arc::clone(&sink)).await {
            Ok((rx, watcher)) => Ok(BleLink { peripheral, rx, watcher, sink, write_lock: tokio::sync::Mutex::new(()) }),
            Err(message) => {
                let _ = peripheral.disconnect().await;
                Err(message)
            }
        }
    }
}

/// A connected device.
pub struct BleLink {
    peripheral: Peripheral,
    rx: Characteristic,
    watcher: JoinHandle<()>,
    sink: Arc<Sink>,
    write_lock: tokio::sync::Mutex<()>,
}

impl BleLink {
    pub async fn write(&self, bytes: &[u8]) -> Result<(), String> {
        let _line = self.write_lock.lock().await;
        for chunk in bytes.chunks(WRITE_CHUNK) {
            self.peripheral
                .write(&self.rx, chunk, WriteType::WithResponse)
                .await
                .map_err(|e| format!("Could not send over Bluetooth: {e}"))?;
        }
        Ok(())
    }

    pub async fn close(&self) {
        self.sink.end(CLOSED_BY_APP);
        self.watcher.abort();
        let _ = self.peripheral.disconnect().await;
    }
}

/// Finds the RX characteristic, subscribes to TX and starts forwarding notifications and the disconnect event.
async fn setup(
    peripheral: &Peripheral,
    adapter: &Adapter,
    sink: Arc<Sink>,
) -> Result<(Characteristic, JoinHandle<()>), String> {
    peripheral.discover_services().await.map_err(|e| bluetooth_error(&e))?;
    let characteristics = peripheral.characteristics();
    let find_char = |uuid: Uuid| characteristics.iter().find(|c| c.uuid == uuid).cloned();
    let (Some(rx), Some(tx)) = (find_char(NUS_RX), find_char(NUS_TX)) else {
        return Err("This device has no CaznicOS Bluetooth link. Is CaznicOS installed?".into());
    };
    let mut notifications = peripheral.notifications().await.map_err(|e| bluetooth_error(&e))?;
    let mut events = adapter.events().await.map_err(|e| bluetooth_error(&e))?;
    peripheral.subscribe(&tx).await.map_err(|e| bluetooth_error(&e))?;

    let id = peripheral.id();
    let watcher = tokio::spawn(async move {
        loop {
            tokio::select! {
                Some(note) = notifications.next() => if note.uuid == NUS_TX { sink.data(note.value) },
                Some(event) = events.next() => if matches!(event, CentralEvent::DeviceDisconnected(ref gone) if *gone == id) {
                    sink.end(LOST);
                    return;
                },
                else => { sink.end(LOST); return; }
            }
        }
    });
    Ok((rx, watcher))
}

async fn find(adapter: &Adapter, id: &str) -> Result<Peripheral, String> {
    let peripherals = adapter.peripherals().await.map_err(|e| bluetooth_error(&e))?;
    peripherals
        .into_iter()
        .find(|p| p.id().to_string() == id)
        .ok_or_else(|| "The device is no longer around. Search again.".to_string())
}

fn is_caznic(name: &str, services: &[Uuid]) -> bool {
    name.starts_with(NAME_PREFIX) || services.contains(&NUS_SERVICE)
}

fn bluetooth_error(error: &btleplug::Error) -> String {
    match error {
        btleplug::Error::PermissionDenied => {
            "CaznicOS may not use Bluetooth. Allow it in the system settings (Privacy & Security → Bluetooth).".into()
        }
        _ => format!("Bluetooth: {error}"),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn recognises_caznic_devices_by_name_or_service() {
        assert!(is_caznic("Caznic-1234", &[]));
        assert!(is_caznic("", &[NUS_SERVICE]));
        assert!(!is_caznic("Headphones", &[uuid!("0000180f-0000-1000-8000-00805f9b34fb")]));
    }
}
