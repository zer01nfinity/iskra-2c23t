// The meter's USB CDC serial port: found by its USB ids, opened exclusively
// (TIOCEXCL on macOS/Linux; COM ports are exclusive on Windows), so a second
// program cannot interleave its commands with ours.
use super::{DataSender, Transport};
use crate::error::{Error, Result};
use serialport::{ClearBuffer, SerialPortType};
use std::io::{ErrorKind, Read, Write};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::time::Duration;

pub const VENDOR_ID: u16 = 0x2E3C;
pub const PRODUCT_ID: u16 = 0x5720;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PortInfo {
    pub path: String,
    pub vendor_id: u16,
    pub product_id: u16,
    pub serial: String,
}

impl PortInfo {
    pub fn is_openscope(&self) -> bool {
        self.vendor_id == VENDOR_ID && self.product_id == PRODUCT_ID
    }
}

/// Every USB serial port with its ids. On macOS only the callout devices
/// (/dev/cu.*): the /dev/tty.* twins wait for carrier on open.
pub fn list() -> Vec<PortInfo> {
    let Ok(ports) = serialport::available_ports() else { return Vec::new() };
    ports
        .into_iter()
        .filter(|p| !(cfg!(target_os = "macos") && p.port_name.starts_with("/dev/tty.")))
        .filter_map(|p| match p.port_type {
            SerialPortType::UsbPort(u) => Some(PortInfo {
                path: p.port_name,
                vendor_id: u.vid,
                product_id: u.pid,
                serial: u.serial_number.unwrap_or_default(),
            }),
            _ => None,
        })
        .collect()
}

pub fn find_openscope() -> Option<PortInfo> {
    list().into_iter().find(PortInfo::is_openscope)
}

pub struct SerialTransport {
    pub path: String,
    writer: Mutex<Option<Box<dyn serialport::SerialPort>>>,
    stop: Arc<AtomicBool>,
}

impl SerialTransport {
    pub fn new(path: &str) -> Self {
        SerialTransport { path: path.to_string(), writer: Mutex::new(None), stop: Arc::new(AtomicBool::new(false)) }
    }

    fn open_port(&self) -> Result<Box<dyn serialport::SerialPort>> {
        let builder = serialport::new(&self.path, 115_200).timeout(Duration::from_millis(50));
        #[cfg(unix)]
        let port: Box<dyn serialport::SerialPort> = {
            let mut p = serialport::TTYPort::open(&builder).map_err(|e| open_error(&self.path, e))?;
            p.set_exclusive(true).map_err(|_| Error::Io(format!("{} is in use by another program", self.path)))?;
            Box::new(p)
        };
        #[cfg(not(unix))]
        let port = builder.open().map_err(|e| open_error(&self.path, e))?;
        Ok(port)
    }
}

fn open_error(path: &str, e: serialport::Error) -> Error {
    match e.kind {
        serialport::ErrorKind::NoDevice => Error::Io(format!("{path} is in use by another program or gone")),
        _ => Error::Io(format!("cannot open {path}: {}", e.description)),
    }
}

impl Transport for SerialTransport {
    fn start(&self, data: DataSender) -> Result<()> {
        let mut port = self.open_port()?;
        // DTR up: the firmware treats a host without DTR as gone.
        let _ = port.write_data_terminal_ready(true);
        let _ = port.write_request_to_send(true);
        let _ = port.clear(ClearBuffer::All);
        let mut reader = port.try_clone().map_err(|e| Error::Io(e.to_string()))?;
        *self.writer.lock().unwrap() = Some(port);
        let stop = self.stop.clone();
        std::thread::Builder::new()
            .name("openscope-serial".into())
            .spawn(move || {
                let mut buf = vec![0u8; 16384];
                while !stop.load(Ordering::SeqCst) {
                    match reader.read(&mut buf) {
                        Ok(0) => break, // unplugged
                        Ok(n) => {
                            if data.send(buf[..n].to_vec()).is_err() {
                                break;
                            }
                        }
                        Err(e)
                            if matches!(
                                e.kind(),
                                ErrorKind::TimedOut | ErrorKind::Interrupted | ErrorKind::WouldBlock
                            ) => {}
                        Err(_) => break, // unplugged or switched off
                    }
                }
                // dropping `data` tells the link that the port is gone
            })
            .map_err(|e| Error::Io(e.to_string()))?;
        Ok(())
    }

    fn write(&self, data: &[u8]) -> Result<()> {
        let mut guard = self.writer.lock().unwrap();
        let port = guard.as_mut().ok_or(Error::Closed)?;
        let mut off = 0;
        let mut spins = 0;
        while off < data.len() {
            match port.write(&data[off..]) {
                Ok(n) if n > 0 => off += n,
                Ok(_) => return Err(Error::Io("write failed".into())),
                Err(e)
                    if matches!(e.kind(), ErrorKind::TimedOut | ErrorKind::Interrupted | ErrorKind::WouldBlock)
                        && spins < 200 =>
                {
                    spins += 1;
                    std::thread::sleep(Duration::from_millis(2));
                }
                Err(e) => return Err(Error::Io(format!("write failed: {e}"))),
            }
        }
        let _ = port.flush();
        Ok(())
    }

    fn close(&self) {
        self.stop.store(true, Ordering::SeqCst);
        self.writer.lock().unwrap().take();
    }
}

impl Drop for SerialTransport {
    fn drop(&mut self) {
        self.close();
    }
}
