// Finding the bootloader's "FNIRSI IAP" volume: diskutil on macOS, lsblk on
// Linux, drive letters on Windows. The parsers are plain functions so every
// platform's sample output is tested everywhere.
pub mod diskutil;
pub mod lsblk;
#[cfg(windows)]
pub mod windows;

use crate::{label_matches, IAP_MAX_BYTES};

/// The bootloader volume as the OS sees it.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct IapVolume {
    /// The raw device the helper writes: `/dev/rdisk4`, `/dev/sdb`, `\\.\E:`.
    pub device: String,
    /// The OS's own name for it: `disk4`, `sdb`, `E:`.
    pub id: String,
    /// Size of the device (or partition) in bytes.
    pub size: u64,
    /// The label the OS reports ("FNIRSI IAP").
    pub label: String,
    /// Where it is mounted, if it is.
    pub mount_point: Option<String>,
}

/// True when a label and size can only be the bootloader volume.
pub fn is_iap(label: &str, size: u64) -> bool {
    label_matches(label) && size > 0 && size <= IAP_MAX_BYTES
}

/// Every FNIRSI IAP volume attached right now.
pub fn find_all() -> Result<Vec<IapVolume>, String> {
    #[cfg(target_os = "macos")]
    return diskutil::find();
    #[cfg(target_os = "linux")]
    return lsblk::find();
    #[cfg(windows)]
    return windows::find();
    #[cfg(not(any(target_os = "macos", target_os = "linux", windows)))]
    return Err("flashing is supported on macOS, Linux and Windows only".into());
}

/// The one FNIRSI IAP volume attached, `None` when there is none. Two of them
/// at once is an error: we would not know which meter to write.
pub fn find() -> Result<Option<IapVolume>, String> {
    let mut all = find_all()?;
    match all.len() {
        0 => Ok(None),
        1 => Ok(all.pop()),
        n => Err(format!("{n} FNIRSI IAP volumes are attached; connect only one meter")),
    }
}
