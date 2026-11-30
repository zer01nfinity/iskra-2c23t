// One error type for the protocol, the link and the session. The texts match
// what the firmware and the old app showed, so the UI and the servers can
// print them as they are.
use thiserror::Error;

#[derive(Debug, Clone, PartialEq, Eq, Error)]
pub enum Error {
    // command builders
    #[error("empty command")]
    EmptyCommand,
    #[error("command must be a single line")]
    Multiline,
    #[error("command longer than 95 bytes")]
    TooLong,
    #[error("{0}")]
    BadArb(String),

    // framing
    /// A text line where a block was expected ("ERR ..." when the meter cannot produce it).
    #[error("{}", strip_err(.0))]
    TextInsteadOfBlock(String),
    #[error("malformed block header")]
    MalformedHeader,

    // link
    #[error("link closed")]
    Closed,
    #[error("timeout: {0}")]
    Timeout(String),
    #[error("no response from the device")]
    NoResponse,

    // session
    #[error("not connected")]
    NotConnected,
    /// "ERR ..." reply, without the prefix.
    #[error("{0}")]
    Device(String),
    #[error("{0}")]
    Protocol(String),
    #[error("{0}")]
    Io(String),

    // screen images
    #[error("not an R565 image")]
    NotR565,
    #[error("corrupt R565 image")]
    CorruptR565,
    #[error("not a BMP image")]
    NotBmp,
    #[error("unsupported BMP ({0} bit)")]
    UnsupportedBmp(u16),
    #[error("truncated BMP")]
    TruncatedBmp,
}

fn strip_err(line: &str) -> String {
    match line.strip_prefix("ERR") {
        Some(rest) => rest.trim().to_string(),
        None => line.to_string(),
    }
}

impl From<std::io::Error> for Error {
    fn from(e: std::io::Error) -> Self {
        Error::Io(e.to_string())
    }
}

pub type Result<T> = std::result::Result<T, Error>;
