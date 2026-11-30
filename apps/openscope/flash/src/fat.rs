// The FNIRSI IAP volume as bytes: checks that a snapshot really is that volume,
// injects the firmware into a copy of it with fatfs (what flash_macos.py does
// with `mcopy -o`), and finds the sector runs that differ so only those are
// written back to the device.
use crate::{label_matches, IAP_LABEL, IAP_MAX_BYTES};
use fatfs::{FatType, FileSystem, FsOptions};
use std::io::{Cursor, Read, Write};

/// Why a snapshot is not something we may write to.
#[derive(Debug, Clone, PartialEq, Eq, thiserror::Error)]
pub enum VolumeError {
    #[error("not a FAT volume (bad 0x55AA boot sector signature)")]
    NoBootSignature,
    #[error("unexpected bytes-per-sector {0} in the boot sector")]
    BadSectorSize(u16),
    #[error("the file system is {fs} bytes but the device has only {device}")]
    LargerThanDevice { fs: u64, device: u64 },
    #[error("volume is {0} bytes, more than a FNIRSI IAP volume can be (4 MB)")]
    TooLarge(u64),
    #[error("volume is {0}, not FAT12")]
    NotFat12(String),
    #[error("volume label is \"{0}\", not \"FNIRSI IAP\"")]
    WrongLabel(String),
    #[error("FAT error: {0}")]
    Fat(String),
    #[error("the firmware read back from the prepared volume differs from the image")]
    ReadBackMismatch,
    #[error("writing the firmware changed no sector")]
    NothingChanged,
}

/// Geometry of a checked FNIRSI IAP volume.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct VolumeLayout {
    /// Bytes per sector from the boot sector.
    pub sector_size: usize,
    /// Bytes the file system spans (total sectors × sector size).
    pub fs_bytes: u64,
    /// The label found in the boot sector or root directory.
    pub label: String,
}

/// `count` consecutive sectors starting at sector `start`.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct SectorRun {
    pub start: u64,
    pub count: u64,
}

fn le16(b: &[u8], at: usize) -> u16 {
    u16::from_le_bytes([b[at], b[at + 1]])
}

/// Bytes per sector from a boot sector (the first bytes of the volume).
pub fn bpb_sector_size(boot: &[u8]) -> Result<usize, VolumeError> {
    if boot.len() < 512 || boot[510] != 0x55 || boot[511] != 0xAA {
        return Err(VolumeError::NoBootSignature);
    }
    let bps = le16(boot, 11);
    if ![512, 1024, 2048, 4096].contains(&bps) {
        return Err(VolumeError::BadSectorSize(bps));
    }
    Ok(bps as usize)
}

/// Bytes the file system spans according to its boot sector.
pub fn bpb_fs_bytes(boot: &[u8]) -> Result<u64, VolumeError> {
    let bps = bpb_sector_size(boot)? as u64;
    let small = u64::from(le16(boot, 0x13));
    let sectors = if small != 0 {
        small
    } else {
        u64::from(u32::from_le_bytes([boot[0x20], boot[0x21], boot[0x22], boot[0x23]]))
    };
    Ok(sectors * bps)
}

fn fat_err(e: std::io::Error) -> VolumeError {
    VolumeError::Fat(e.to_string())
}

/// Checks that `volume` (exactly the bytes the file system spans) is the
/// bootloader's FAT12 volume labelled "FNIRSI IAP", at most 4 MB.
pub fn check_iap_volume(volume: &[u8]) -> Result<VolumeLayout, VolumeError> {
    let sector_size = bpb_sector_size(volume)?;
    let fs_bytes = bpb_fs_bytes(volume)?;
    if fs_bytes > IAP_MAX_BYTES {
        return Err(VolumeError::TooLarge(fs_bytes));
    }
    if fs_bytes != volume.len() as u64 {
        return Err(VolumeError::LargerThanDevice { fs: fs_bytes, device: volume.len() as u64 });
    }
    // Mount a copy: fatfs never writes on a read-only walk, but a copy makes it certain.
    let mut copy = volume.to_vec();
    let fs = FileSystem::new(Cursor::new(&mut copy[..]), FsOptions::new()).map_err(fat_err)?;
    if fs.fat_type() != FatType::Fat12 {
        return Err(VolumeError::NotFat12(format!("{:?}", fs.fat_type()).to_uppercase()));
    }
    let bpb_label = fs.volume_label();
    let dir_label = fs.read_volume_label_from_root_dir().map_err(fat_err)?.unwrap_or_default();
    let label = [bpb_label, dir_label]
        .into_iter()
        .find(|l| label_matches(l))
        .ok_or_else(|| VolumeError::WrongLabel(fs.volume_label().trim().to_string()))?;
    Ok(VolumeLayout { sector_size, fs_bytes, label })
}

/// Returns a copy of `volume` with `firmware` stored in the root directory as
/// `name` (an existing file of that name is overwritten, like `mcopy -o`). The
/// copy is mounted again and the file read back before it is returned.
pub fn inject(volume: &[u8], name: &str, firmware: &[u8]) -> Result<Vec<u8>, VolumeError> {
    let mut after = volume.to_vec();
    {
        let fs = FileSystem::new(Cursor::new(&mut after[..]), FsOptions::new()).map_err(fat_err)?;
        {
            let mut file = fs.root_dir().create_file(name).map_err(fat_err)?;
            file.truncate().map_err(fat_err)?;
            file.write_all(firmware).map_err(fat_err)?;
            file.flush().map_err(fat_err)?;
        }
        fs.unmount().map_err(fat_err)?;
    }
    let mut back = Vec::new();
    {
        let mut copy = after.clone();
        let fs = FileSystem::new(Cursor::new(&mut copy[..]), FsOptions::new()).map_err(fat_err)?;
        fs.root_dir().open_file(name).map_err(fat_err)?.read_to_end(&mut back).map_err(fat_err)?;
    }
    if back != firmware {
        return Err(VolumeError::ReadBackMismatch);
    }
    Ok(after)
}

/// Runs of sectors whose contents differ between `before` and `after` (which
/// must have the same length), in ascending order.
pub fn changed_runs(before: &[u8], after: &[u8], sector: usize) -> Vec<SectorRun> {
    assert_eq!(before.len(), after.len(), "volume size changed during injection");
    let n = before.len() / sector;
    let differs = |i: usize| before[i * sector..(i + 1) * sector] != after[i * sector..(i + 1) * sector];
    let mut runs = Vec::new();
    let mut i = 0;
    while i < n {
        if differs(i) {
            let start = i;
            while i < n && differs(i) {
                i += 1;
            }
            runs.push(SectorRun { start: start as u64, count: (i - start) as u64 });
        } else {
            i += 1;
        }
    }
    runs
}

/// A prepared write: the new volume bytes and the sectors that must be written.
#[derive(Debug, Clone)]
pub struct Plan {
    pub layout: VolumeLayout,
    pub after: Vec<u8>,
    pub runs: Vec<SectorRun>,
}

impl Plan {
    /// Sectors to write in total.
    pub fn sectors(&self) -> u64 {
        self.runs.iter().map(|r| r.count).sum()
    }
}

/// Checks the snapshot, injects the firmware and computes the changed runs.
pub fn plan(before: &[u8], name: &str, firmware: &[u8]) -> Result<Plan, VolumeError> {
    let layout = check_iap_volume(before)?;
    let after = inject(before, name, firmware)?;
    let runs = changed_runs(before, &after, layout.sector_size);
    if runs.is_empty() {
        return Err(VolumeError::NothingChanged);
    }
    debug_assert!(runs.iter().all(|r| (r.start + r.count) * layout.sector_size as u64 <= layout.fs_bytes));
    Ok(Plan { layout, after, runs })
}

/// An empty FNIRSI IAP volume with the geometry mformat gives a 1 MB image
/// (512-byte sectors and clusters, 2 FATs, 224 root entries), for tests and
/// dry runs.
pub fn blank_iap_volume(bytes: u64) -> Vec<u8> {
    let mut v = vec![0u8; bytes as usize];
    let mut label = [b' '; 11];
    label[..IAP_LABEL.len()].copy_from_slice(IAP_LABEL.as_bytes());
    let opts = fatfs::FormatVolumeOptions::new()
        .bytes_per_sector(512)
        .bytes_per_cluster(512)
        .fat_type(FatType::Fat12)
        .fats(2)
        .max_root_dir_entries(224)
        .media(0xF8)
        .volume_id(0x4AE6_6753)
        .volume_label(label);
    fatfs::format_volume(Cursor::new(&mut v[..]), opts).expect("formatting an in-memory volume");
    v
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;
    use crate::image::tests_support::sample_firmware;
    use std::process::Command;

    /// A bootloader-like volume: blank, plus Ready.TXT.
    pub(crate) fn iap_volume() -> Vec<u8> {
        let mut v = blank_iap_volume(1024 * 1024);
        {
            let fs = FileSystem::new(Cursor::new(&mut v[..]), FsOptions::new()).unwrap();
            fs.root_dir().create_file("Ready.TXT").unwrap().write_all(b"Ready\r\n").unwrap();
            fs.unmount().unwrap();
        }
        v
    }

    /// Renames the volume in the boot sector and the root-directory label entry.
    pub(crate) fn relabel(v: &mut [u8], label: &[u8; 11]) {
        v[0x2B..0x36].copy_from_slice(label);
        for e in (13 * 512..27 * 512).step_by(32) {
            if v[e + 11] == 0x08 {
                v[e..e + 11].copy_from_slice(label);
            }
        }
    }

    fn read_file(volume: &[u8], name: &str) -> Vec<u8> {
        let mut copy = volume.to_vec();
        let fs = FileSystem::new(Cursor::new(&mut copy[..]), FsOptions::new()).unwrap();
        let mut out = Vec::new();
        fs.root_dir().open_file(name).unwrap().read_to_end(&mut out).unwrap();
        out
    }

    #[test]
    fn blank_volume_has_iap_geometry() {
        let v = blank_iap_volume(1024 * 1024);
        assert_eq!(bpb_sector_size(&v), Ok(512));
        assert_eq!(bpb_fs_bytes(&v), Ok(1024 * 1024));
        assert_eq!(le16(&v, 0x16), 6, "sectors per FAT");
        assert_eq!(le16(&v, 0x11), 224, "root entries");
        let layout = check_iap_volume(&v).unwrap();
        assert_eq!(layout.label, "FNIRSI IAP");
    }

    #[test]
    fn refuses_other_volumes() {
        assert_eq!(check_iap_volume(&[0u8; 1024]), Err(VolumeError::NoBootSignature));
        let mut v = iap_volume();
        v[0x2B..0x36].copy_from_slice(b"NO NAME    ");
        assert!(check_iap_volume(&v).is_ok(), "the root-directory label still says FNIRSI IAP");
        relabel(&mut v, b"NO NAME    ");
        assert_eq!(check_iap_volume(&v), Err(VolumeError::WrongLabel("NO NAME".into())));
        let mut v = iap_volume();
        v[11] = 0x10; // 4112 bytes per sector
        assert!(matches!(check_iap_volume(&v), Err(VolumeError::BadSectorSize(_))));
        let v = iap_volume();
        assert!(matches!(check_iap_volume(&v[..512 * 1024]), Err(VolumeError::LargerThanDevice { .. })));
        // A FAT16 volume with the right label is still refused.
        let mut big = vec![0u8; 16 * 1024 * 1024];
        let mut label = [b' '; 11];
        label[..10].copy_from_slice(b"FNIRSI IAP");
        fatfs::format_volume(
            Cursor::new(&mut big[..]),
            fatfs::FormatVolumeOptions::new().fat_type(FatType::Fat16).volume_label(label),
        )
        .unwrap();
        assert_eq!(check_iap_volume(&big), Err(VolumeError::TooLarge(16 * 1024 * 1024)));
        let mut fat16 = vec![0u8; 4 * 1024 * 1024];
        fatfs::format_volume(
            Cursor::new(&mut fat16[..]),
            fatfs::FormatVolumeOptions::new().fat_type(FatType::Fat16).bytes_per_cluster(512).volume_label(label),
        )
        .unwrap();
        assert_eq!(check_iap_volume(&fat16), Err(VolumeError::NotFat12("FAT16".into())));
    }

    #[test]
    fn changed_runs_groups_sectors() {
        let before = vec![0u8; 8 * 512];
        let mut after = before.clone();
        for s in [1usize, 2, 5, 7] {
            after[s * 512 + 3] = 1;
        }
        let runs = changed_runs(&before, &after, 512);
        assert_eq!(
            runs,
            vec![SectorRun { start: 1, count: 2 }, SectorRun { start: 5, count: 1 }, SectorRun { start: 7, count: 1 }]
        );
        assert!(changed_runs(&before, &before, 512).is_empty());
    }

    fn check_injection(firmware: &[u8], name: &str) {
        let before = iap_volume();
        let p = plan(&before, name, firmware).unwrap();
        assert_eq!(read_file(&p.after, name), firmware);
        assert_eq!(read_file(&p.after, "Ready.TXT"), b"Ready\r\n");
        // Every sector outside the runs is untouched.
        let sect = p.layout.sector_size;
        let in_run = |s: u64| p.runs.iter().any(|r| s >= r.start && s < r.start + r.count);
        for s in 0..(before.len() / sect) as u64 {
            let range = s as usize * sect..(s as usize + 1) * sect;
            assert_eq!(before[range.clone()] == p.after[range], !in_run(s), "sector {s}");
        }
        // Boot sector unchanged; FAT copies, root dir and data changed; the
        // data sectors are exactly the image, contiguous from cluster 2.
        assert!(!in_run(0));
        let first_data = 1 + 2 * 6 + 224 * 32 / 512;
        let data_sectors = firmware.len().div_ceil(sect) as u64;
        assert!(in_run(1) && in_run(7) && in_run(13), "FAT1, FAT2, root dir: {:?}", p.runs);
        // Ready.TXT owns cluster 2; the image follows it.
        assert_eq!(&p.after[(first_data as usize + 1) * sect..][..firmware.len()], firmware);
        assert_eq!(p.runs.last().unwrap().start + p.runs.last().unwrap().count, first_data + 1 + data_sectors);
        // Injecting the same image again overwrites it in place.
        let again = plan(&p.after, name, firmware);
        assert!(matches!(again, Err(VolumeError::NothingChanged)) || again.is_ok());
        let p2 = plan(&before, name, &firmware[..firmware.len() / 2]).unwrap();
        let p3 = plan(&p2.after, name, firmware).unwrap();
        assert_eq!(read_file(&p3.after, name), firmware);
    }

    #[test]
    fn injects_sample_firmware() {
        check_injection(&sample_firmware(), "F2C23T-v2026.10.1-u11-HW4.0-08007000.bin");
    }

    #[test]
    fn injects_dist_images() {
        let files = crate::image::tests_support::dist_images();
        if files.is_empty() {
            eprintln!("skipped: no images in dist/");
        }
        for f in files {
            let name = f.file_name().unwrap().to_str().unwrap();
            check_injection(&std::fs::read(&f).unwrap(), name);
        }
    }

    fn mtools() -> Option<(String, String)> {
        let find = |t: &str| {
            Command::new(t).arg("--version").output().ok().filter(|o| o.status.success()).map(|_| t.to_string())
        };
        Some((find("mformat")?, find("mcopy")?))
    }

    /// Same sectors change as with `mcopy -o` (flash_macos.py), on both an
    /// mformat-made volume and ours; the image data lands on the same sectors.
    #[test]
    fn matches_mcopy_when_available() {
        let Some((mformat, mcopy)) = mtools() else {
            eprintln!("skipped: mtools not installed");
            return;
        };
        let firmware = crate::image::tests_support::dist_images()
            .first()
            .map(|p| std::fs::read(p).unwrap())
            .unwrap_or_else(sample_firmware);
        let name = "F2C23T-v2026.10.1-u11-HW4.0-08007000.bin";
        let dir = std::env::temp_dir().join(format!("openscope-flash-test-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let fw_path = dir.join(name);
        std::fs::write(&fw_path, &firmware).unwrap();
        let run = |cmd: &mut Command| assert!(cmd.env("MTOOLS_SKIP_CHECK", "1").status().unwrap().success(), "{cmd:?}");

        // mformat-made volume: our injection vs mcopy.
        let img = dir.join("mformat.img");
        std::fs::write(&img, vec![0u8; 1024 * 1024]).unwrap();
        run(Command::new(&mformat).arg("-i").arg(&img).args(["-v", IAP_LABEL, "::"]));
        let before = std::fs::read(&img).unwrap();
        check_iap_volume(&before).unwrap();
        let ours = plan(&before, name, &firmware).unwrap();
        run(Command::new(&mcopy).args(["-o", "-i"]).arg(&img).arg(&fw_path).arg(format!("::/{name}")));
        let theirs = std::fs::read(&img).unwrap();
        assert_eq!(changed_runs(&before, &theirs, 512), ours.runs, "same sectors as mcopy");
        // FAT sectors identical; the root dir differs only in timestamps.
        assert_eq!(&ours.after[512..13 * 512], &theirs[512..13 * 512], "FATs");
        let data = (1 + 12 + 14) * 512;
        assert_eq!(&ours.after[data..], &theirs[data..], "data area");
        // And mtools reads our file back.
        std::fs::write(&img, &ours.after).unwrap();
        let out = dir.join("back.bin");
        run(Command::new(&mcopy).arg("-i").arg(&img).arg(format!("::/{name}")).arg(&out));
        assert_eq!(std::fs::read(&out).unwrap(), firmware);
        let _ = std::fs::remove_dir_all(&dir);
    }
}
