//! OpenScope core: the meter's remote protocol, the serial link, the
//! connection session, the demo meter, analysis and the local servers.
//! Everything here is testable without a GUI; the app (`openscope`) and the
//! flasher (`openscope-flash`) build on it.
pub mod analysis;
pub mod error;
pub mod protocol;
pub mod servers;
pub mod session;
pub mod snapshot;
pub mod transport;

pub use error::{Error, Result};
