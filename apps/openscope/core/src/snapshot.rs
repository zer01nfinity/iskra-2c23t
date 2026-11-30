// What the app knows about the meter at one moment: shared by the views, the
// tray widget and the local servers (HTTP API, SCPI, MQTT).
use crate::protocol::replies::{Idn, MeterReading, SystemInfo};
use std::time::SystemTime;

#[derive(Debug, Clone, Default, PartialEq)]
pub struct DeviceSnapshot {
    pub connected: bool,
    pub demo: bool,
    pub idn: Option<Idn>,
    pub reading: Option<MeterReading>,
    pub reading_time: Option<SystemTime>,
    pub system: Option<SystemInfo>,
    pub screen: String,
}

/// Milliseconds since 1970.
pub fn unix_ms(t: SystemTime) -> i64 {
    t.duration_since(SystemTime::UNIX_EPOCH).map(|d| d.as_millis() as i64).unwrap_or(0)
}
