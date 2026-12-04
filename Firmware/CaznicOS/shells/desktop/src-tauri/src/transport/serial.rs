//! USB link (PLAN §6.1): the ESP32-S3's USB-Serial-JTAG port (VID 0x303A, PID 0x1001), a plain byte stream.
//!
//! A reader thread forwards whatever arrives; the 5 ms read timeout batches bytes that arrive close together and lets
//! the thread notice a requested stop. Writes go through a second handle with a longer timeout, so a device that is
//! briefly busy does not fail a write. Opening must not reset the chip: see `release_reset_lines`.

use std::io::{ErrorKind, Read, Write};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::thread::{self, JoinHandle};
use std::time::Duration;

use serialport::{SerialPort, SerialPortInfo, SerialPortType};

use super::{CLOSED_BY_APP, DeviceHint, Sink};

pub const ESPRESSIF_VID: u16 = 0x303a;
pub const USB_JTAG_PID: u16 = 0x1001;
const BAUD: u32 = 115_200;
const READ_TIMEOUT: Duration = Duration::from_millis(5);
const WRITE_TIMEOUT: Duration = Duration::from_millis(500);
const UNPLUGGED: &str = "The USB cable was unplugged";

/// Espressif USB serial ports, for the device list and the flasher.
pub fn list() -> Result<Vec<DeviceHint>, String> {
    let ports = serialport::available_ports().map_err(|e| format!("Could not list USB ports: {e}"))?;
    Ok(board_ports(ports))
}

/// Keeps Espressif USB ports. macOS lists every device twice (`/dev/cu.*` and `/dev/tty.*`); only the call-out
/// device is kept, because opening the `tty` one waits for a carrier signal that never comes.
pub fn board_ports(ports: Vec<SerialPortInfo>) -> Vec<DeviceHint> {
    ports
        .into_iter()
        .filter(|port| !port.port_name.starts_with("/dev/tty."))
        .filter_map(|port| match port.port_type {
            SerialPortType::UsbPort(usb) if usb.vid == ESPRESSIF_VID => Some(DeviceHint {
                label: if usb.pid == USB_JTAG_PID { "ESP32-S3".into() } else { "Espressif serial".into() },
                detail: Some(match usb.serial_number {
                    Some(serial) if !serial.is_empty() => format!("{} · {serial}", port.port_name),
                    _ => port.port_name.clone(),
                }),
                id: port.port_name,
                rssi: None,
            }),
            _ => None,
        })
        .collect()
}

/// An open serial port and its reader thread.
pub struct SerialLink {
    name: String,
    port: Mutex<Box<dyn SerialPort>>,
    stop: Arc<AtomicBool>,
    reader: Mutex<Option<JoinHandle<()>>>,
    sink: Arc<Sink>,
}

pub fn open(name: &str, sink: Arc<Sink>) -> Result<SerialLink, String> {
    let mut port = serialport::new(name, BAUD).timeout(READ_TIMEOUT).open().map_err(|e| open_error(name, &e))?;
    release_reset_lines(port.as_mut());
    let reader = port.try_clone().map_err(|e| open_error(name, &e))?;
    // On macOS and Linux the timeout belongs to the handle, so the reader keeps its 5 ms. On Windows it belongs to the
    // port: the reader then waits up to the write timeout for the first byte, which only slows down closing.
    port.set_timeout(WRITE_TIMEOUT).map_err(|e| open_error(name, &e))?;
    let stop = Arc::new(AtomicBool::new(false));
    let reader = spawn_reader(reader, Arc::clone(&sink), Arc::clone(&stop));
    Ok(SerialLink { name: name.to_owned(), port: Mutex::new(port), stop, reader: Mutex::new(Some(reader)), sink })
}

impl SerialLink {
    pub fn write(&self, bytes: &[u8]) -> Result<(), String> {
        let mut port = self.port.lock().map_err(|_| "The USB port is unusable".to_string())?;
        port.write_all(bytes).and_then(|()| port.flush()).map_err(|e| format!("Could not send over USB: {e}"))
    }

    /// Stops the reader thread and closes the port. Waits for the thread (at most one read timeout), so the port is
    /// free again when this returns: the flasher opens it right after. The port itself closes when the last handle
    /// to this link is dropped.
    pub fn close(&self) {
        self.stop.store(true, Ordering::SeqCst);
        self.sink.end(CLOSED_BY_APP);
        let reader = self.reader.lock().ok().and_then(|mut slot| slot.take());
        if let Some(reader) = reader {
            let _ = reader.join();
        }
    }

    pub fn port_name(&self) -> &str {
        &self.name
    }
}

/// USB-Serial-JTAG resets the chip while RTS is asserted without DTR, and selects download mode while DTR is asserted
/// without RTS (only sampled at reset). Ports usually open with both asserted, so RTS is released first: the
/// intermediate state is harmless "DTR only", never "RTS only". To verify on hardware (PLAN §12).
fn release_reset_lines(port: &mut dyn SerialPort) {
    let _ = port.write_request_to_send(false);
    let _ = port.write_data_terminal_ready(false);
}

fn spawn_reader(mut reader: Box<dyn SerialPort>, sink: Arc<Sink>, stop: Arc<AtomicBool>) -> JoinHandle<()> {
    thread::spawn(move || {
        let mut buf = [0u8; 4096];
        while !stop.load(Ordering::SeqCst) {
            match reader.read(&mut buf) {
                Ok(0) => {}
                Ok(n) => sink.data(buf[..n].to_vec()),
                Err(e) if matches!(e.kind(), ErrorKind::TimedOut | ErrorKind::Interrupted | ErrorKind::WouldBlock) => {}
                Err(_) => {
                    if !stop.load(Ordering::SeqCst) {
                        sink.end(UNPLUGGED);
                    }
                    return;
                }
            }
        }
    })
}

fn open_error(name: &str, error: &serialport::Error) -> String {
    match error.kind() {
        serialport::ErrorKind::NoDevice => {
            format!("{name} is gone. Plug the board in and search again.")
        }
        serialport::ErrorKind::Io(ErrorKind::PermissionDenied) => {
            format!("{name} is busy or not allowed. Close other programs that use it (serial monitors, IDEs).")
        }
        _ => format!("Could not open {name}: {error}"),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serialport::UsbPortInfo;

    fn usb(name: &str, vid: u16, pid: u16, serial: Option<&str>) -> SerialPortInfo {
        SerialPortInfo {
            port_name: name.into(),
            port_type: SerialPortType::UsbPort(UsbPortInfo {
                vid,
                pid,
                serial_number: serial.map(Into::into),
                manufacturer: None,
                product: None,
            }),
        }
    }

    #[test]
    fn lists_espressif_call_out_ports_only() {
        let ports = vec![
            usb("/dev/cu.usbmodem1101", ESPRESSIF_VID, USB_JTAG_PID, Some("F4:12:FA:00:11:22")),
            usb("/dev/tty.usbmodem1101", ESPRESSIF_VID, USB_JTAG_PID, Some("F4:12:FA:00:11:22")),
            usb("/dev/cu.usbserial-10", 0x2341, 0x0043, None),
            SerialPortInfo {
                port_name: "/dev/cu.Bluetooth-Incoming-Port".into(),
                port_type: SerialPortType::BluetoothPort,
            },
            usb("COM7", ESPRESSIF_VID, 0x0002, None),
        ];
        let hints = board_ports(ports);
        assert_eq!(hints.len(), 2);
        assert_eq!(hints[0].id, "/dev/cu.usbmodem1101");
        assert_eq!(hints[0].label, "ESP32-S3");
        assert_eq!(hints[0].detail.as_deref(), Some("/dev/cu.usbmodem1101 · F4:12:FA:00:11:22"));
        assert_eq!(hints[1].id, "COM7");
        assert_eq!(hints[1].label, "Espressif serial");
        assert_eq!(hints[1].detail.as_deref(), Some("COM7"));
    }
}
