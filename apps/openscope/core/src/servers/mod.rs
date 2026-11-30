// Local servers: HTTP API, SCPI socket, MQTT publisher. Ported from the
// Swift app's OpenScopeCore/Servers, with the same tests.
pub mod api;
pub mod http;
pub mod mqtt;
pub mod scpi;
pub mod support;

pub use api::{ApiEndpoint, ApiStatus, LocalApiServer};
pub use mqtt::{MqttConfig, MqttDeviceStatus, MqttError, MqttPublisher, MqttState, MqttStatus};
pub use scpi::{ScpiServer, ScpiStatus};
pub use support::{forward_readings, DeviceAccess, ReadingPayload, SerialGate, ServerError};
