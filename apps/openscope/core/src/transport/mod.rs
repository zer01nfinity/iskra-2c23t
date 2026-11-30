// Byte transports (the meter's USB serial port, the demo meter, test doubles)
// and the request/response link on top of them.
pub mod demo;
pub mod frame;
pub mod link;
pub mod serial;

use crate::error::Result;
use tokio::sync::mpsc::UnboundedSender;

/// Incoming bytes. The transport drops its sender when it goes away
/// (unplugged, closed), which is how the link learns about it.
pub type DataSender = UnboundedSender<Vec<u8>>;

/// A full-duplex byte pipe. `start` begins delivering incoming bytes to
/// `data`; `write` may be called from any thread.
pub trait Transport: Send + Sync + 'static {
    fn start(&self, data: DataSender) -> Result<()>;
    fn write(&self, data: &[u8]) -> Result<()>;
    fn close(&self);
}
