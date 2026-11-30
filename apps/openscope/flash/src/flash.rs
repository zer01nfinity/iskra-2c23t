// The whole flash for the app, blocking (run it on a thread): check the image,
// wait for the FNIRSI IAP volume, run the elevated helper, wait for OpenScope
// to come back on USB serial.
use crate::elevate::{run_elevated, HelperExit};
use crate::helper::{HelperArgs, HelperEvent};
use crate::image::{inspect, volume_file_name, FirmwareInfo, ImageError};
use crate::volume::{self, IapVolume};
use openscope_core::transport::serial::find_openscope;
use std::fmt;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::{Duration, Instant};

/// How to flash.
#[derive(Debug, Clone)]
pub struct FlashOptions {
    /// How long to wait for the FNIRSI IAP volume (the meter entering its bootloader).
    pub bootloader_timeout: Duration,
    /// How long to wait for OpenScope to show up on USB serial after the write.
    pub reboot_timeout: Duration,
    /// Read the volume and plan the write, but write nothing.
    pub dry_run: bool,
    /// The executable that understands `flash-helper` (default: this one).
    pub helper_exe: Option<PathBuf>,
    /// Set to true to give up while waiting (before the helper runs, or after it).
    pub cancel: Option<Arc<AtomicBool>>,
}

impl Default for FlashOptions {
    fn default() -> Self {
        FlashOptions {
            bootloader_timeout: Duration::from_secs(180),
            reboot_timeout: Duration::from_secs(90),
            dry_run: false,
            helper_exe: None,
            cancel: None,
        }
    }
}

/// Where the flash is.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Stage {
    CheckingImage,
    /// Waiting for the FNIRSI IAP volume; seconds left.
    WaitingForBootloader {
        remaining_s: u64,
    },
    BootloaderFound(IapVolume),
    /// The OS asks for administrator approval.
    Authorizing,
    /// Sectors written so far.
    Writing {
        done: u64,
        total: u64,
    },
    /// Waiting for the meter to restart with the new firmware.
    WaitingForMeter,
    Finished,
}

impl fmt::Display for Stage {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Stage::CheckingImage => f.write_str("Checking the firmware image…"),
            Stage::WaitingForBootloader { remaining_s } => write!(
                f,
                "Waiting for the meter's bootloader ({remaining_s} s left). If nothing happens: power off, hold MENU and press Power."
            ),
            Stage::BootloaderFound(v) => write!(f, "Bootloader volume found: {} ({} bytes).", v.device, v.size),
            Stage::Authorizing => f.write_str("Waiting for administrator approval…"),
            Stage::Writing { done, total } => write!(f, "Writing firmware: {done} of {total} sectors…"),
            Stage::WaitingForMeter => f.write_str("Written. Waiting for the meter to restart…"),
            Stage::Finished => f.write_str("Done."),
        }
    }
}

/// What a flash did.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FlashReport {
    /// The name the image got on the volume.
    pub file_name: String,
    pub firmware: FirmwareInfo,
    pub volume: IapVolume,
    /// Sectors written (or, for a dry run, that would be).
    pub sectors: u64,
    /// The changed runs as (first sector, count).
    pub runs: Vec<(u64, u64)>,
    pub dry_run: bool,
    /// The device disappeared before the last sector: the bootloader took the
    /// image and restarted (flash_macos.py counts this as flashed).
    pub rebooted_mid_write: bool,
    /// OpenScope's serial port once it came back; `None` when it did not
    /// within the timeout (it often powers off after a flash: press Power).
    pub meter_port: Option<String>,
}

impl fmt::Display for FlashReport {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        let version = if self.firmware.version.is_empty() { "no version" } else { &self.firmware.version };
        let what = format!("{} ({version}, {})", self.file_name, self.firmware.hw);
        if self.dry_run {
            return write!(
                f,
                "Dry run: {what} would take {} sectors in {} runs. Nothing was written.",
                self.sectors,
                self.runs.len()
            );
        }
        write!(f, "Wrote {what}: {} sectors in {} runs.", self.sectors, self.runs.len())?;
        match &self.meter_port {
            Some(port) => write!(f, " OpenScope is running again on {port}."),
            None => f.write_str(
                " The meter has not come back on USB yet: if its screen is dark, press Power; if it still shows the bootloader, flash again.",
            ),
        }
    }
}

/// Why flashing stopped.
#[derive(Debug, Clone, PartialEq, Eq, thiserror::Error)]
pub enum FlashError {
    #[error("cannot read {0}")]
    Read(String),
    #[error("the firmware file name must contain \"F2C23T\" and end in \".bin\" (got \"{0}\")")]
    BadFileName(String),
    #[error("{0}: {1}")]
    Image(String, ImageError),
    #[error("the meter's bootloader volume (FNIRSI IAP) did not appear within {0} s; power off, hold MENU and press Power with USB connected")]
    BootloaderTimeout(u64),
    #[error("cannot look for the bootloader volume: {0}")]
    Discovery(String),
    #[error("flashing was cancelled; nothing was written")]
    Cancelled,
    #[error("administrator approval was cancelled; nothing was written")]
    AuthorizationCancelled,
    #[error("administrator approval failed; nothing was written")]
    AuthorizationDenied,
    #[error("cannot start the flasher: {0}")]
    Launch(String),
    #[error("{0}")]
    Helper(String),
}

/// A checked image: the name it gets on the volume and what it contains.
pub fn check_image(path: &Path) -> Result<(String, FirmwareInfo), FlashError> {
    let name = volume_file_name(path)
        .ok_or_else(|| FlashError::BadFileName(path.file_name().unwrap_or_default().to_string_lossy().into_owned()))?;
    let data = std::fs::read(path).map_err(|e| FlashError::Read(format!("{}: {e}", path.display())))?;
    let info = inspect(&data).map_err(|e| FlashError::Image(name.clone(), e))?;
    Ok((name, info))
}

fn cancelled(opts: &FlashOptions) -> bool {
    opts.cancel.as_ref().is_some_and(|c| c.load(Ordering::Relaxed))
}

fn wait_for_bootloader(opts: &FlashOptions, progress: &mut impl FnMut(Stage)) -> Result<IapVolume, FlashError> {
    let start = Instant::now();
    let mut last_report = None;
    loop {
        if let Some(v) = volume::find().map_err(FlashError::Discovery)? {
            return Ok(v);
        }
        let elapsed = start.elapsed();
        if elapsed >= opts.bootloader_timeout {
            return Err(FlashError::BootloaderTimeout(opts.bootloader_timeout.as_secs()));
        }
        let remaining_s = (opts.bootloader_timeout - elapsed).as_secs();
        if last_report != Some(remaining_s) {
            progress(Stage::WaitingForBootloader { remaining_s });
            last_report = Some(remaining_s);
        }
        if cancelled(opts) {
            return Err(FlashError::Cancelled);
        }
        std::thread::sleep(Duration::from_millis(500));
    }
}

/// OpenScope's serial port, once it is back and the bootloader volume is gone.
fn wait_for_meter(opts: &FlashOptions) -> Option<String> {
    let start = Instant::now();
    while start.elapsed() < opts.reboot_timeout && !cancelled(opts) {
        if let Some(port) = find_openscope() {
            if matches!(volume::find(), Ok(None)) {
                return Some(port.path);
            }
        }
        std::thread::sleep(Duration::from_secs(1));
    }
    None
}

/// An empty, private progress file for the helper.
fn progress_file() -> Result<PathBuf, FlashError> {
    let nanos = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_nanos()).unwrap_or(0);
    let path = std::env::temp_dir().join(format!("openscope-flash-{}-{nanos}.log", std::process::id()));
    let mut o = std::fs::OpenOptions::new();
    o.write(true).create_new(true);
    #[cfg(unix)]
    std::os::unix::fs::OpenOptionsExt::mode(&mut o, 0o600);
    o.open(&path).map_err(|e| FlashError::Launch(format!("cannot create {}: {e}", path.display())))?;
    Ok(path)
}

/// Flashes `image` onto the meter. The meter must be in its bootloader or get
/// there within `opts.bootloader_timeout` (the app asks a running OpenScope
/// with `Session::enter_bootloader()` first; a meter already in the bootloader
/// is used right away). Blocks; `progress` is called from this thread.
pub fn flash(image: &Path, opts: FlashOptions, mut progress: impl FnMut(Stage)) -> Result<FlashReport, FlashError> {
    progress(Stage::CheckingImage);
    let image = std::fs::canonicalize(image).map_err(|e| FlashError::Read(format!("{}: {e}", image.display())))?;
    let (file_name, firmware) = check_image(&image)?;

    let volume = wait_for_bootloader(&opts, &mut progress)?;
    progress(Stage::BootloaderFound(volume.clone()));

    let exe = match &opts.helper_exe {
        Some(p) => p.clone(),
        None => std::env::current_exe().map_err(|e| FlashError::Launch(e.to_string()))?,
    };
    let log = progress_file()?;
    let args = HelperArgs {
        device: volume.device.clone(),
        firmware: image.clone(),
        progress_file: Some(log.clone()),
        dry_run: opts.dry_run,
    }
    .to_args();
    progress(Stage::Authorizing);
    let (events, exit) = run_elevated(&exe, &args, &log, &mut |e| {
        if let HelperEvent::Write { done, total } = e {
            progress(Stage::Writing { done: *done, total: *total });
        }
    });
    let _ = std::fs::remove_file(&log);

    let runs = events
        .iter()
        .find_map(|e| match e {
            HelperEvent::Plan { runs, .. } => Some(runs.clone()),
            _ => None,
        })
        .unwrap_or_default();
    let mut report = FlashReport {
        file_name,
        firmware,
        volume,
        sectors: 0,
        runs,
        dry_run: opts.dry_run,
        rebooted_mid_write: false,
        meter_port: None,
    };
    match events.iter().rev().find(|e| e.is_success() || matches!(e, HelperEvent::Error(_))) {
        Some(HelperEvent::Done { sectors }) | Some(HelperEvent::DryRun { sectors }) => report.sectors = *sectors,
        Some(HelperEvent::Rebooted { done, .. }) => {
            report.sectors = *done;
            report.rebooted_mid_write = true;
        }
        Some(HelperEvent::Error(text)) => return Err(FlashError::Helper(text.clone())),
        _ => {
            return Err(match exit {
                HelperExit::Cancelled => FlashError::AuthorizationCancelled,
                HelperExit::Denied => FlashError::AuthorizationDenied,
                HelperExit::LaunchFailed(s) => FlashError::Launch(s),
                HelperExit::Exited(code, err) => FlashError::Helper(format!(
                    "the flasher stopped without a result (exit code {}){}",
                    code.map_or("none".into(), |c| c.to_string()),
                    if err.trim().is_empty() { String::new() } else { format!(": {}", err.trim()) }
                )),
            })
        }
    }

    if !opts.dry_run {
        progress(Stage::WaitingForMeter);
        report.meter_port = wait_for_meter(&opts);
    }
    progress(Stage::Finished);
    Ok(report)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::image::tests_support::sample_firmware;

    #[test]
    fn check_image_reports_name_and_contents() {
        let dir = std::env::temp_dir().join(format!("openscope-check-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let good = dir.join("F2C23T-test.bin");
        std::fs::write(&good, sample_firmware()).unwrap();
        let (name, info) = check_image(&good).unwrap();
        assert_eq!(name, "F2C23T-test.bin");
        assert_eq!(info.hw, "HW4.0");
        let bad_name = dir.join("firmware.bin");
        std::fs::write(&bad_name, sample_firmware()).unwrap();
        assert_eq!(check_image(&bad_name), Err(FlashError::BadFileName("firmware.bin".into())));
        let small = dir.join("F2C23T-small.bin");
        std::fs::write(&small, [0u8; 100]).unwrap();
        assert_eq!(
            check_image(&small).unwrap_err().to_string(),
            "F2C23T-small.bin: file too small for a firmware image"
        );
        assert!(matches!(check_image(&dir.join("F2C23T-missing.bin")), Err(FlashError::Read(_))));
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn texts_read_well() {
        assert_eq!(Stage::Writing { done: 16, total: 302 }.to_string(), "Writing firmware: 16 of 302 sectors…");
        let report = FlashReport {
            file_name: "F2C23T-x.bin".into(),
            firmware: inspect(&sample_firmware()).unwrap(),
            volume: IapVolume {
                device: "/dev/rdisk4".into(),
                id: "disk4".into(),
                size: 1 << 20,
                label: "FNIRSI IAP".into(),
                mount_point: None,
            },
            sectors: 302,
            runs: vec![(1, 1), (7, 1), (13, 1), (27, 299)],
            dry_run: false,
            rebooted_mid_write: false,
            meter_port: Some("/dev/cu.usbmodem1".into()),
        };
        assert_eq!(
            report.to_string(),
            "Wrote F2C23T-x.bin (v2026.10.1-u11, HW4.0): 302 sectors in 4 runs. OpenScope is running again on /dev/cu.usbmodem1."
        );
        assert!(FlashError::AuthorizationCancelled.to_string().contains("nothing was written"));
    }
}
