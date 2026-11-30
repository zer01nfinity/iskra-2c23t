//! openscope-flash: installs OpenScope firmware on the FNIRSI 2C23T through
//! its stock USB bootloader on macOS, Linux and Windows.
//!
//! In bootloader mode the meter shows a ~1 MB FAT12 volume labelled
//! "FNIRSI IAP" and parses the sectors the host writes as they arrive. Copying
//! the image through the OS file system fails (macOS adds "._" sidecars, and
//! no OS promises the write order), so this crate never does that: it
//! snapshots the raw volume, injects the image into the snapshot in memory
//! ([`fat`]), and writes back only the sectors that changed, after checking
//! label, size (≤ 4 MB) and FAT12. Raw devices need administrator rights, so
//! the write runs in `openscope flash-helper …` ([`helper_main`]), started
//! through the OS's elevation prompt ([`elevate`]). [`flash`] drives it all.
pub mod elevate;
pub mod fat;
mod flash;
pub mod helper;
pub mod image;
pub mod volume;

pub use flash::{check_image, flash, FlashError, FlashOptions, FlashReport, Stage};
pub use helper::helper_main;
pub use image::{FirmwareInfo, ImageError};
pub use volume::IapVolume;

/// Label of the bootloader volume.
pub const IAP_LABEL: &str = "FNIRSI IAP";
/// No IAP volume is larger (it is ~1 MB; the meter's own storage is 8 MB).
pub const IAP_MAX_BYTES: u64 = 4 * 1024 * 1024;
/// The first argument that makes the app run [`helper_main`].
pub const HELPER_COMMAND: &str = "flash-helper";

/// True for the IAP label, ignoring case and padding.
pub fn label_matches(label: &str) -> bool {
    label.trim().eq_ignore_ascii_case(IAP_LABEL)
}
