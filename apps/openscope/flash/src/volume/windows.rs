// Windows: the FNIRSI IAP volume is the drive letter whose label is
// "FNIRSI IAP" (GetVolumeInformationW); its raw path is \\.\X:. The helper
// locks and dismounts that volume before writing sectors to it.
use super::{is_iap, IapVolume};
use windows_sys::Win32::Storage::FileSystem::{
    GetDiskFreeSpaceExW, GetDriveTypeW, GetLogicalDrives, GetVolumeInformationW,
};

const DRIVE_REMOVABLE: u32 = 2;
const DRIVE_FIXED: u32 = 3;

pub(crate) fn wide(s: &str) -> Vec<u16> {
    s.encode_utf16().chain(std::iter::once(0)).collect()
}

fn from_wide(buf: &[u16]) -> String {
    let end = buf.iter().position(|c| *c == 0).unwrap_or(buf.len());
    String::from_utf16_lossy(&buf[..end])
}

/// Label, file-system name and size of the volume mounted at `X:\`.
pub(crate) fn volume_info(letter: char) -> Option<(String, String, u64)> {
    let root = wide(&format!("{letter}:\\"));
    // SAFETY: `root` is NUL-terminated; buffers and their lengths match.
    unsafe {
        let kind = GetDriveTypeW(root.as_ptr());
        if kind != DRIVE_REMOVABLE && kind != DRIVE_FIXED {
            return None;
        }
        let mut label = [0u16; 261];
        let mut fs = [0u16; 261];
        let (mut serial, mut max_len, mut flags) = (0u32, 0u32, 0u32);
        if GetVolumeInformationW(
            root.as_ptr(),
            label.as_mut_ptr(),
            label.len() as u32,
            &mut serial,
            &mut max_len,
            &mut flags,
            fs.as_mut_ptr(),
            fs.len() as u32,
        ) == 0
        {
            return None;
        }
        let mut total = 0u64;
        if GetDiskFreeSpaceExW(root.as_ptr(), std::ptr::null_mut(), &mut total, std::ptr::null_mut()) == 0 {
            return None;
        }
        Some((from_wide(&label), from_wide(&fs), total))
    }
}

/// Every attached FNIRSI IAP volume (FAT file system, removable or fixed drive).
pub fn find() -> Result<Vec<IapVolume>, String> {
    // SAFETY: no arguments.
    let mask = unsafe { GetLogicalDrives() };
    let mut out = Vec::new();
    for (i, letter) in ('A'..='Z').enumerate() {
        if mask & (1 << i) == 0 {
            continue;
        }
        let Some((label, fs, size)) = volume_info(letter) else { continue };
        if fs.eq_ignore_ascii_case("FAT") && is_iap(&label, size) {
            out.push(IapVolume {
                device: format!("\\\\.\\{letter}:"),
                id: format!("{letter}:"),
                size,
                label: label.trim().to_string(),
                mount_point: Some(format!("{letter}:\\")),
            });
        }
    }
    Ok(out)
}
