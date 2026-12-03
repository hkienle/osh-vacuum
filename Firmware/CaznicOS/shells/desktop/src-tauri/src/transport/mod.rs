//! Byte links to a device (PLAN §8.2), behind four commands the webview's `Transport` uses:
//! `transport_list`, `transport_open`, `transport_write`, `transport_close`.
//!
//! Only bytes cross this boundary; framing and the protocol live in the shared app. One link is open at a time.
//! Received bytes go to the webview through a raw IPC channel; the end of a link is reported once on a second channel.

pub mod ble;
pub mod serial;

use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering};

use serde::{Deserialize, Serialize};
use tauri::State;
use tauri::ipc::{Channel, InvokeBody, InvokeResponseBody, Request};
use tokio::sync::Mutex;

/// Reason reported when the app closed the link itself.
pub const CLOSED_BY_APP: &str = "closed";

#[derive(Debug, Clone, Copy, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum Kind {
    Usb,
    Ble,
}

/// A device the app can list (mirrors `DeviceHint` in app/src/platform.ts).
#[derive(Debug, Clone, PartialEq, Serialize)]
pub struct DeviceHint {
    pub id: String,
    pub label: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub detail: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub rssi: Option<i16>,
}

/// Where a link delivers what it receives. Reports the end of the link at most once.
pub struct Sink {
    data: Channel<InvokeResponseBody>,
    closed: Channel<String>,
    ended: AtomicBool,
}

impl Sink {
    pub fn new(data: Channel<InvokeResponseBody>, closed: Channel<String>) -> Arc<Self> {
        Arc::new(Self { data, closed, ended: AtomicBool::new(false) })
    }

    pub fn data(&self, bytes: Vec<u8>) {
        if !self.has_ended() {
            let _ = self.data.send(InvokeResponseBody::Raw(bytes));
        }
    }

    pub fn end(&self, reason: &str) {
        if !self.ended.swap(true, Ordering::SeqCst) {
            let _ = self.closed.send(reason.to_owned());
        }
    }

    pub fn has_ended(&self) -> bool {
        self.ended.load(Ordering::SeqCst)
    }
}

/// An open link of either kind.
pub enum Link {
    Serial(serial::SerialLink),
    Ble(ble::BleLink),
}

impl Link {
    async fn write(&self, bytes: &[u8]) -> Result<(), String> {
        match self {
            Link::Serial(link) => link.write(bytes),
            Link::Ble(link) => link.write(bytes).await,
        }
    }

    async fn close(&self) {
        match self {
            Link::Serial(link) => link.close(),
            Link::Ble(link) => link.close().await,
        }
    }

    /// The serial port this link holds, if any (the flasher needs the port to itself).
    pub fn serial_port(&self) -> Option<&str> {
        match self {
            Link::Serial(link) => Some(link.port_name()),
            Link::Ble(_) => None,
        }
    }
}

/// The one open link, if any. The lock is held only to look the link up or swap it, never across a write or a
/// close: a write that hangs (Bluetooth) must not keep `transport_close` waiting.
#[derive(Default)]
pub struct Links {
    current: Mutex<Option<Arc<Link>>>,
}

impl Links {
    /// Closes the open link, if any.
    pub async fn close(&self) {
        let link = self.current.lock().await.take();
        if let Some(link) = link {
            link.close().await;
        }
    }

    /// Closes the open link if it uses `port`.
    pub async fn release_port(&self, port: &str) {
        let link = {
            let mut current = self.current.lock().await;
            if current.as_deref().and_then(Link::serial_port) == Some(port) { current.take() } else { None }
        };
        if let Some(link) = link {
            link.close().await;
        }
    }

    async fn current(&self) -> Option<Arc<Link>> {
        self.current.lock().await.clone()
    }
}

/// Devices that can be connected: board serial ports, or Caznic devices found in a 4 s Bluetooth scan.
#[tauri::command]
pub async fn transport_list(kind: Kind, central: State<'_, ble::Central>) -> Result<Vec<DeviceHint>, String> {
    match kind {
        Kind::Usb => serial::list(),
        Kind::Ble => central.list().await,
    }
}

/// Opens a link, closing the previous one first.
#[tauri::command]
pub async fn transport_open(
    kind: Kind,
    id: String,
    on_data: Channel<InvokeResponseBody>,
    on_close: Channel<String>,
    links: State<'_, Links>,
    central: State<'_, ble::Central>,
) -> Result<(), String> {
    links.close().await;
    let sink = Sink::new(on_data, on_close);
    let link = match kind {
        Kind::Usb => Link::Serial(serial::open(&id, sink)?),
        Kind::Ble => Link::Ble(central.open(&id, sink).await?),
    };
    *links.current.lock().await = Some(Arc::new(link));
    Ok(())
}

/// Writes the raw request body (a Uint8Array on the JavaScript side) to the open link.
#[tauri::command]
pub async fn transport_write(request: Request<'_>, links: State<'_, Links>) -> Result<(), String> {
    let InvokeBody::Raw(bytes) = request.body() else {
        return Err("transport_write expects raw bytes".into());
    };
    match links.current().await {
        Some(link) => link.write(bytes).await,
        None => Err("No device is connected".into()),
    }
}

#[tauri::command]
pub async fn transport_close(links: State<'_, Links>) -> Result<(), String> {
    links.close().await;
    Ok(())
}
