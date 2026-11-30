// Firmware images for the meter: sanity checks before flashing (port of
// FirmwareImage.inspect from the Swift app) and the file-name rule the
// bootloader relies on.
use std::path::Path;

/// Why an image is not an application image for the meter.
#[derive(Debug, Clone, PartialEq, Eq, thiserror::Error)]
pub enum ImageError {
    #[error("file too small for a firmware image")]
    TooSmall,
    /// The limit in KB.
    #[error("larger than {0} KB")]
    TooLarge(usize),
    #[error("no valid stack pointer: not an F2C23T app image")]
    BadStackPointer,
    #[error("reset vector is not Thumb code")]
    NotThumb,
    #[error("reset vector outside the application area")]
    ResetOutsideApp,
}

/// What [`inspect`] found in an application image.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FirmwareInfo {
    pub size: usize,
    /// Initial stack pointer (vector table word 0).
    pub stack_pointer: u32,
    /// Reset handler address (vector table word 1, Thumb bit set).
    pub reset_vector: u32,
    /// Flash address the image was linked for.
    pub base: u32,
    /// "HW4.0" or "LT / older".
    pub hw: &'static str,
    /// "v2026.10.1-u10", or empty when the image carries no version string.
    pub version: String,
}

const RAM_START: u32 = 0x2000_0000;
const RAM_END: u32 = 0x2003_6078;
const BASES: [(u32, &str); 2] = [(0x0800_7000, "HW4.0"), (0x0800_8000, "LT / older")];
/// Largest application image in bytes.
pub const MAX_SIZE: usize = 224 * 1024;

/// Checks that `data` is an application image for the meter and tells which
/// hardware it was linked for.
pub fn inspect(data: &[u8]) -> Result<FirmwareInfo, ImageError> {
    if data.len() < 1024 {
        return Err(ImageError::TooSmall);
    }
    if data.len() > MAX_SIZE {
        return Err(ImageError::TooLarge(MAX_SIZE / 1024));
    }
    let word = |at: usize| u32::from_le_bytes([data[at], data[at + 1], data[at + 2], data[at + 3]]);
    let sp = word(0);
    let reset = word(4);
    if !(RAM_START..=RAM_END).contains(&sp) || sp % 4 != 0 {
        return Err(ImageError::BadStackPointer);
    }
    if reset & 1 != 1 {
        return Err(ImageError::NotThumb);
    }
    // The reset handler follows the vector table, so the highest base below
    // it is the one the image was linked for.
    let (base, hw) = BASES
        .iter()
        .filter(|(b, _)| reset > *b && u64::from(reset) < u64::from(*b) + MAX_SIZE as u64)
        .max_by_key(|(b, _)| *b)
        .copied()
        .ok_or(ImageError::ResetOutsideApp)?;
    Ok(FirmwareInfo { size: data.len(), stack_pointer: sp, reset_vector: reset, base, hw, version: find_version(data) })
}

/// The first `v<4 digits>.<digits>.<digits>[-u<digits>]` in the image.
pub fn find_version(b: &[u8]) -> String {
    let is_digit = |i: usize| i < b.len() && b[i].is_ascii_digit();
    let digits = |i: usize| {
        let mut j = i;
        while is_digit(j) {
            j += 1;
        }
        j
    };
    for i in 0..b.len() {
        if b[i] != b'v' {
            continue;
        }
        let mut j = i + 1;
        if digits(j) - j < 4 {
            continue;
        }
        j += 4;
        if j >= b.len() || b[j] != b'.' {
            continue;
        }
        let minor_end = digits(j + 1);
        if minor_end <= j + 1 || minor_end >= b.len() || b[minor_end] != b'.' {
            continue;
        }
        let mut end = digits(minor_end + 1);
        if end <= minor_end + 1 {
            continue;
        }
        if end + 2 < b.len() && b[end] == b'-' && b[end + 1] == b'u' {
            let u_end = digits(end + 2);
            if u_end > end + 2 {
                end = u_end;
            }
        }
        return String::from_utf8_lossy(&b[i..end]).into_owned();
    }
    String::new()
}

/// The name the image gets on the FNIRSI IAP volume: its own file name, which
/// must contain "F2C23T" and end in ".bin" (the bootloader looks for an
/// `F2C23T*.bin` entry). `None` when the name does not qualify.
pub fn volume_file_name(path: &Path) -> Option<String> {
    let name = path.file_name()?.to_str()?;
    (name.to_uppercase().contains("F2C23T") && name.to_lowercase().ends_with(".bin")).then(|| name.to_string())
}

#[cfg(test)]
pub(crate) mod tests_support {
    use std::path::PathBuf;

    /// A minimal image: vector table words, zeros, `text` at offset 512.
    pub(crate) fn image(sp: u32, reset: u32, size: usize, text: &str) -> Vec<u8> {
        let mut d = vec![0u8; size];
        d[0..4].copy_from_slice(&sp.to_le_bytes());
        d[4..8].copy_from_slice(&reset.to_le_bytes());
        d[512..512 + text.len()].copy_from_slice(text.as_bytes());
        d
    }

    /// A 150 KB HW4.0 image with non-repeating contents.
    pub(crate) fn sample_firmware() -> Vec<u8> {
        let mut d = image(0x2003_6000, 0x0800_7135, 150 * 1024 + 77, "v2026.10.1-u11\0");
        for (i, b) in d.iter_mut().enumerate().skip(1024) {
            *b = (i.wrapping_mul(2_654_435_761) >> 13) as u8;
        }
        d
    }

    /// dist/ of the repository this crate lives in (or, in a git worktree under
    /// .claude/worktrees, of the main checkout).
    pub(crate) fn dist_images() -> Vec<PathBuf> {
        let manifest = PathBuf::from(env!("CARGO_MANIFEST_DIR"));
        for dir in manifest.ancestors() {
            let dist = dir.join("dist");
            if let Ok(entries) = std::fs::read_dir(&dist) {
                let mut files: Vec<PathBuf> = entries
                    .filter_map(|e| e.ok().map(|e| e.path()))
                    .filter(|p| p.extension().is_some_and(|x| x == "bin"))
                    .collect();
                if !files.is_empty() {
                    files.sort();
                    return files;
                }
            }
        }
        Vec::new()
    }
}

#[cfg(test)]
mod tests {
    use super::tests_support::{dist_images, image};
    use super::*;

    #[test]
    fn built_images_pass() {
        let files = dist_images();
        if files.is_empty() {
            eprintln!("skipped: no images in dist/");
            return;
        }
        for f in files {
            let name = f.file_name().unwrap().to_str().unwrap().to_string();
            let info = inspect(&std::fs::read(&f).unwrap()).unwrap();
            assert_eq!(info.hw == "HW4.0", name.contains("HW4.0"), "{name}");
            assert!(info.version.starts_with("v20"), "{name}: {}", info.version);
            assert!(name.contains(&info.version), "{name}: {}", info.version);
        }
    }

    #[test]
    fn bad_images_are_refused() {
        assert_eq!(inspect(&[0; 10]), Err(ImageError::TooSmall));
        assert_eq!(inspect(&vec![0; 225 * 1024]).unwrap_err().to_string(), "larger than 224 KB");
        assert!(inspect(&image(0x1234_5678, 0x0800_7101, 4096, "")).unwrap_err().to_string().contains("stack pointer"));
        // not word aligned
        assert_eq!(inspect(&image(0x2003_6002, 0x0800_7101, 4096, "")), Err(ImageError::BadStackPointer));
        assert_eq!(inspect(&image(0x2003_6000, 0x0800_7100, 4096, "")), Err(ImageError::NotThumb));
        // into the bootloader
        assert!(inspect(&image(0x2003_6000, 0x0800_0101, 4096, "")).unwrap_err().to_string().contains("outside"));
    }

    #[test]
    fn base_and_version() {
        let hw4 = inspect(&image(0x2003_6000, 0x0800_7135, 4096, "xx v2026.10.1-u10\0")).unwrap();
        assert_eq!(hw4.base, 0x0800_7000);
        assert_eq!(hw4.hw, "HW4.0");
        assert_eq!(hw4.version, "v2026.10.1-u10");
        assert_eq!(hw4.size, 4096);
        assert_eq!(hw4.stack_pointer, 0x2003_6000);
        let lt = inspect(&image(0x2000_8000, 0x0800_8201, 4096, "v12.1.1 v2026.3.12-ux")).unwrap();
        assert_eq!(lt.hw, "LT / older");
        assert_eq!(lt.version, "v2026.3.12");
        assert_eq!(inspect(&image(0x2000_8000, 0x0800_8201, 4096, "")).unwrap().version, "");
        assert_eq!(find_version(b"v20261.1.1 v2026.1"), "");
    }

    #[test]
    fn file_name_rule() {
        let ok = Path::new("/x/F2C23T-v2026.10.1-u11-HW4.0-08007000.bin");
        assert_eq!(volume_file_name(ok).as_deref(), Some("F2C23T-v2026.10.1-u11-HW4.0-08007000.bin"));
        assert!(volume_file_name(Path::new("f2c23t.BIN")).is_some());
        assert!(volume_file_name(Path::new("firmware.bin")).is_none());
        assert!(volume_file_name(Path::new("F2C23T.hex")).is_none());
    }
}
