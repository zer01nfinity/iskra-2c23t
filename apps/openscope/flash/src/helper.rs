// The privileged half of the flasher: `openscope flash-helper …`, started with
// administrator rights. It finds the FNIRSI IAP volume again, refuses any
// other device, snapshots the volume, injects the firmware in memory and
// writes back only the changed sectors, one sector per write, in ascending
// order (what flash_macos.py does with dd). Progress goes to stdout and to a
// progress file as `@openscope-flash …` lines.
use crate::fat::{self, VolumeError};
use crate::image::{inspect, volume_file_name};
use crate::volume::{self, IapVolume};
use crate::{HELPER_COMMAND, IAP_MAX_BYTES};
use std::fmt;
use std::io::{self, Read, Seek, SeekFrom, Write};
use std::path::{Path, PathBuf};

/// Prefix of every progress line.
pub const EVENT_PREFIX: &str = "@openscope-flash";

/// One progress line of the helper.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum HelperEvent {
    /// The checked volume: device, bytes the file system spans, sector size.
    Volume { device: String, bytes: u64, sector: usize },
    /// Sectors to write and the runs (`start+count`).
    Plan { sectors: u64, runs: Vec<(u64, u64)> },
    /// Sectors written so far.
    Write { done: u64, total: u64 },
    /// All sectors written and synced.
    Done { sectors: u64 },
    /// Dry run: nothing written.
    DryRun { sectors: u64 },
    /// The device went away during the write: the bootloader took the image and
    /// rebooted (flash_macos.py treats this as flashed).
    Rebooted { done: u64, total: u64 },
    /// The helper gave up; nothing more follows.
    Error(String),
}

impl HelperEvent {
    /// The line the helper prints for this event.
    pub fn to_line(&self) -> String {
        let body = match self {
            HelperEvent::Volume { device, bytes, sector } => format!("volume {bytes} {sector} {device}"),
            HelperEvent::Plan { sectors, runs } => {
                let list: Vec<String> = runs.iter().map(|(s, n)| format!("{s}+{n}")).collect();
                format!("plan {sectors} {}", list.join(","))
            }
            HelperEvent::Write { done, total } => format!("write {done} {total}"),
            HelperEvent::Done { sectors } => format!("done {sectors}"),
            HelperEvent::DryRun { sectors } => format!("dry-run {sectors}"),
            HelperEvent::Rebooted { done, total } => format!("rebooted {done} {total}"),
            HelperEvent::Error(text) => format!("error {}", text.replace(['\r', '\n'], " ")),
        };
        format!("{EVENT_PREFIX} {body}")
    }

    /// Parses a progress line; `None` for anything else.
    pub fn parse(line: &str) -> Option<Self> {
        let rest = line.trim_end_matches(['\r', '\n']).strip_prefix(EVENT_PREFIX)?.strip_prefix(' ')?;
        let (kind, args) = rest.split_once(' ').unwrap_or((rest, ""));
        let mut nums = args.split(' ').map(|s| s.parse::<u64>().ok());
        let mut num = || nums.next().flatten();
        Some(match kind {
            "volume" => {
                let mut parts = args.splitn(3, ' ');
                let bytes = parts.next()?.parse().ok()?;
                let sector = parts.next()?.parse().ok()?;
                HelperEvent::Volume { device: parts.next()?.to_string(), bytes, sector }
            }
            "plan" => {
                let (sectors, list) = args.split_once(' ').unwrap_or((args, ""));
                let runs = list
                    .split(',')
                    .filter(|r| !r.is_empty())
                    .map(|r| {
                        let (s, n) = r.split_once('+')?;
                        Some((s.parse().ok()?, n.parse().ok()?))
                    })
                    .collect::<Option<Vec<_>>>()?;
                HelperEvent::Plan { sectors: sectors.parse().ok()?, runs }
            }
            "write" => HelperEvent::Write { done: num()?, total: num()? },
            "done" => HelperEvent::Done { sectors: num()? },
            "dry-run" => HelperEvent::DryRun { sectors: num()? },
            "rebooted" => HelperEvent::Rebooted { done: num()?, total: num()? },
            "error" => HelperEvent::Error(args.to_string()),
            _ => return None,
        })
    }

    /// True for the events that end a successful run.
    pub fn is_success(&self) -> bool {
        matches!(self, HelperEvent::Done { .. } | HelperEvent::DryRun { .. } | HelperEvent::Rebooted { .. })
    }
}

/// Why the helper stopped. The exit code tells the kind.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum HelperError {
    /// Bad command line (exit code 1).
    Usage(String),
    /// A check failed; nothing was written (exit code 2).
    Refused(String),
    /// Reading or writing the device failed (exit code 3).
    Io(String),
}

impl HelperError {
    /// The process exit code for this error.
    pub fn exit_code(&self) -> i32 {
        match self {
            HelperError::Usage(_) => 1,
            HelperError::Refused(_) => 2,
            HelperError::Io(_) => 3,
        }
    }
}

impl fmt::Display for HelperError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            HelperError::Usage(s) => write!(f, "usage: {s}"),
            HelperError::Refused(s) => write!(f, "refused, nothing written: {s}"),
            HelperError::Io(s) => f.write_str(s),
        }
    }
}

impl From<VolumeError> for HelperError {
    fn from(e: VolumeError) -> Self {
        HelperError::Refused(e.to_string())
    }
}

/// The helper's command line (after `flash-helper`).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HelperArgs {
    /// Raw device of the IAP volume, as volume discovery reports it.
    pub device: String,
    /// The firmware image; its file name is the name on the volume.
    pub firmware: PathBuf,
    /// Existing file the progress lines are appended to.
    pub progress_file: Option<PathBuf>,
    /// Read and plan only.
    pub dry_run: bool,
}

impl HelperArgs {
    /// The full argument list for the executable, starting with `flash-helper`.
    pub fn to_args(&self) -> Vec<String> {
        let mut a = vec![
            HELPER_COMMAND.to_string(),
            "--device".into(),
            self.device.clone(),
            "--firmware".into(),
            self.firmware.to_string_lossy().into_owned(),
        ];
        if let Some(p) = &self.progress_file {
            a.extend(["--progress-file".into(), p.to_string_lossy().into_owned()]);
        }
        if self.dry_run {
            a.push("--dry-run".into());
        }
        a
    }

    /// Parses the arguments; a leading `flash-helper` is skipped.
    pub fn parse(args: &[String]) -> Result<Self, HelperError> {
        let usage = || {
            HelperError::Usage(format!(
                "{HELPER_COMMAND} --device <raw device> --firmware <F2C23T*.bin> [--progress-file <file>] [--dry-run]"
            ))
        };
        let args = args.strip_prefix(&[HELPER_COMMAND.to_string()]).unwrap_or(args);
        let (mut device, mut firmware, mut progress_file, mut dry_run) = (None, None, None, false);
        let mut it = args.iter();
        while let Some(a) = it.next() {
            match a.as_str() {
                "--device" => device = Some(it.next().ok_or_else(usage)?.clone()),
                "--firmware" => firmware = Some(PathBuf::from(it.next().ok_or_else(usage)?)),
                "--progress-file" => progress_file = Some(PathBuf::from(it.next().ok_or_else(usage)?)),
                "--dry-run" => dry_run = true,
                _ => return Err(usage()),
            }
        }
        Ok(HelperArgs {
            device: device.ok_or_else(usage)?,
            firmware: firmware.ok_or_else(usage)?,
            progress_file,
            dry_run,
        })
    }
}

/// True when a write error means the device disappeared (the bootloader
/// rebooted), as flash_macos.py treats "no such device / not configured / I/O".
fn device_gone(e: &io::Error) -> bool {
    let Some(code) = e.raw_os_error() else { return false };
    #[cfg(unix)]
    return [libc::ENXIO, libc::ENODEV, libc::EIO].contains(&code);
    // ERROR_NOT_READY, ERROR_DEV_NOT_EXIST, ERROR_NO_SUCH_DEVICE, ERROR_DEVICE_NOT_CONNECTED
    #[cfg(windows)]
    return [21, 55, 433, 1167].contains(&code);
    #[cfg(not(any(unix, windows)))]
    return false;
}

const CHUNK: usize = 64 * 1024;

/// Snapshots the IAP volume on `dev` (a device of `device_size` bytes), plans
/// the injection of `firmware` as `name` and, unless `dry_run`, writes the
/// changed sectors one by one. Refuses anything that is not a FAT12 volume
/// labelled "FNIRSI IAP" of at most 4 MB; never touches a byte outside the
/// file system it found.
pub fn write_volume<D: Read + Write + Seek>(
    dev: &mut D,
    device: &str,
    device_size: u64,
    name: &str,
    firmware: &[u8],
    dry_run: bool,
    emit: &mut dyn FnMut(HelperEvent),
) -> Result<HelperEvent, HelperError> {
    if device_size == 0 || device_size > IAP_MAX_BYTES {
        return Err(VolumeError::TooLarge(device_size).into());
    }
    let io_err = |what: &str, e: io::Error| HelperError::Io(format!("{what} {device} failed: {e}"));
    // The boot sector, read as 4 KB so it suits any sector size up to 4096.
    let mut boot = vec![0u8; 4096.min(device_size as usize)];
    dev.seek(SeekFrom::Start(0)).map_err(|e| io_err("seeking", e))?;
    dev.read_exact(&mut boot).map_err(|e| io_err("reading", e))?;
    let fs_bytes = fat::bpb_fs_bytes(&boot)?;
    if fs_bytes > IAP_MAX_BYTES {
        return Err(VolumeError::TooLarge(fs_bytes).into());
    }
    if fs_bytes > device_size {
        return Err(VolumeError::LargerThanDevice { fs: fs_bytes, device: device_size }.into());
    }
    let mut before = vec![0u8; fs_bytes as usize];
    dev.seek(SeekFrom::Start(0)).map_err(|e| io_err("seeking", e))?;
    for chunk in before.chunks_mut(CHUNK) {
        dev.read_exact(chunk).map_err(|e| io_err("reading", e))?;
    }
    let plan = fat::plan(&before, name, firmware)?;
    let sect = plan.layout.sector_size;
    emit(HelperEvent::Volume { device: device.to_string(), bytes: fs_bytes, sector: sect });
    let total = plan.sectors();
    emit(HelperEvent::Plan { sectors: total, runs: plan.runs.iter().map(|r| (r.start, r.count)).collect() });
    if dry_run {
        return Ok(HelperEvent::DryRun { sectors: total });
    }
    let mut done = 0u64;
    for run in &plan.runs {
        let fail = |done: u64, e: io::Error| {
            if done > 0 && device_gone(&e) {
                Ok(HelperEvent::Rebooted { done, total })
            } else {
                Err(HelperError::Io(format!("writing sector {} of {device} failed: {e}", run.start)))
            }
        };
        if let Err(e) = dev.seek(SeekFrom::Start(run.start * sect as u64)) {
            return fail(done, e);
        }
        for s in run.start..run.start + run.count {
            let at = s as usize * sect;
            if let Err(e) = dev.write_all(&plan.after[at..at + sect]) {
                return fail(done, e);
            }
            done += 1;
            if done.is_multiple_of(16) || done == total {
                emit(HelperEvent::Write { done, total });
            }
        }
    }
    match dev.flush() {
        Ok(()) => Ok(HelperEvent::Done { sectors: total }),
        Err(e) if device_gone(&e) => Ok(HelperEvent::Rebooted { done, total }),
        Err(e) => Err(io_err("syncing", e)),
    }
}

/// Device I/O through a 4096-byte aligned bounce buffer: Linux O_DIRECT and
/// Windows volume handles want aligned buffers, raw disks want whole sectors.
/// `flush` syncs the device.
pub(crate) struct Aligned<F> {
    inner: F,
    buf: Vec<u8>,
}

const ALIGN: usize = 4096;

fn aligned(buf: &mut Vec<u8>, len: usize) -> &mut [u8] {
    if buf.len() < len + ALIGN {
        buf.resize(len + ALIGN, 0);
    }
    let off = buf.as_ptr().align_offset(ALIGN);
    &mut buf[off..off + len]
}

impl<F> Aligned<F> {
    #[cfg_attr(not(any(unix, windows)), allow(dead_code))]
    pub(crate) fn new(inner: F) -> Self {
        Aligned { inner, buf: Vec::new() }
    }
}

impl<F: Read> Read for Aligned<F> {
    fn read(&mut self, out: &mut [u8]) -> io::Result<usize> {
        let b = aligned(&mut self.buf, out.len());
        let n = self.inner.read(b)?;
        out[..n].copy_from_slice(&b[..n]);
        Ok(n)
    }
}

impl<F: Write + SyncAll> Write for Aligned<F> {
    fn write(&mut self, data: &[u8]) -> io::Result<usize> {
        let b = aligned(&mut self.buf, data.len());
        b.copy_from_slice(data);
        self.inner.write_all(b)?;
        Ok(data.len())
    }

    fn flush(&mut self) -> io::Result<()> {
        self.inner.flush()?;
        self.inner.sync_all()
    }
}

impl<F: Seek> Seek for Aligned<F> {
    fn seek(&mut self, pos: SeekFrom) -> io::Result<u64> {
        self.inner.seek(pos)
    }
}

/// Things that can be synced to the medium.
pub(crate) trait SyncAll {
    fn sync_all(&mut self) -> io::Result<()>;
}

impl SyncAll for std::fs::File {
    fn sync_all(&mut self) -> io::Result<()> {
        std::fs::File::sync_all(self)
    }
}

impl SyncAll for io::Cursor<Vec<u8>> {
    fn sync_all(&mut self) -> io::Result<()> {
        Ok(())
    }
}

/// Opens the volume's raw device for the write (unmounting / locking it first)
/// or, for a dry run, for reading. Returns the device and its size in bytes.
#[cfg(target_os = "macos")]
fn open_device(v: &IapVolume, dry_run: bool) -> Result<(Aligned<std::fs::File>, u64), HelperError> {
    if !dry_run {
        volume::diskutil::unmount(v).map_err(HelperError::Io)?;
    }
    let f = std::fs::OpenOptions::new()
        .read(true)
        .write(!dry_run)
        .open(&v.device)
        .map_err(|e| HelperError::Io(format!("cannot open {}: {e}", v.device)))?;
    Ok((Aligned::new(f), v.size))
}

#[cfg(target_os = "linux")]
fn open_device(v: &IapVolume, dry_run: bool) -> Result<(Aligned<std::fs::File>, u64), HelperError> {
    use std::os::unix::fs::OpenOptionsExt;
    if !dry_run {
        volume::lsblk::unmount(v).map_err(HelperError::Io)?;
    }
    // O_DIRECT|O_SYNC: every sector goes to the device when written, in order,
    // without the page cache rewriting neighbours. O_EXCL fails while mounted.
    let excl = if dry_run { 0 } else { libc::O_EXCL };
    let f = std::fs::OpenOptions::new()
        .read(true)
        .write(!dry_run)
        .custom_flags(libc::O_DIRECT | libc::O_SYNC | excl)
        .open(&v.device)
        .map_err(|e| HelperError::Io(format!("cannot open {} (still mounted?): {e}", v.device)))?;
    Ok((Aligned::new(f), v.size))
}

#[cfg(windows)]
fn open_device(v: &IapVolume, dry_run: bool) -> Result<(Aligned<std::fs::File>, u64), HelperError> {
    use std::os::windows::io::FromRawHandle;
    use windows_sys::Win32::Foundation::{GENERIC_READ, GENERIC_WRITE, INVALID_HANDLE_VALUE};
    use windows_sys::Win32::Storage::FileSystem::{CreateFileW, FILE_SHARE_READ, FILE_SHARE_WRITE, OPEN_EXISTING};
    use windows_sys::Win32::System::Ioctl::{
        FSCTL_ALLOW_EXTENDED_DASD_IO, FSCTL_DISMOUNT_VOLUME, FSCTL_LOCK_VOLUME, GET_LENGTH_INFORMATION,
        IOCTL_DISK_GET_LENGTH_INFO,
    };
    use windows_sys::Win32::System::IO::DeviceIoControl;

    let path = volume::windows::wide(&v.device);
    let access = if dry_run { GENERIC_READ } else { GENERIC_READ | GENERIC_WRITE };
    // SAFETY: `path` is NUL-terminated; the handle is owned by the File below.
    let handle = unsafe {
        CreateFileW(
            path.as_ptr(),
            access,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            std::ptr::null(),
            OPEN_EXISTING,
            0,
            std::ptr::null_mut(),
        )
    };
    if handle == INVALID_HANDLE_VALUE {
        return Err(HelperError::Io(format!("cannot open {}: {}", v.device, io::Error::last_os_error())));
    }
    // SAFETY: a valid handle we own from here on (closed when the File drops,
    // which also releases the volume lock).
    let file = unsafe { std::fs::File::from_raw_handle(handle as _) };
    let ioctl = |code: u32, out: *mut core::ffi::c_void, out_len: u32| {
        let mut returned = 0u32;
        // SAFETY: `handle` is open; `out` points to `out_len` writable bytes or is null.
        let ok = unsafe {
            DeviceIoControl(handle, code, std::ptr::null(), 0, out, out_len, &mut returned, std::ptr::null_mut())
        };
        if ok == 0 {
            Err(io::Error::last_os_error())
        } else {
            Ok(())
        }
    };
    if !dry_run {
        let mut locked = ioctl(FSCTL_LOCK_VOLUME, std::ptr::null_mut(), 0);
        for _ in 0..20 {
            if locked.is_ok() {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(250));
            locked = ioctl(FSCTL_LOCK_VOLUME, std::ptr::null_mut(), 0);
        }
        locked.map_err(|e| HelperError::Io(format!("cannot lock {} (close Explorer windows on it): {e}", v.device)))?;
        ioctl(FSCTL_DISMOUNT_VOLUME, std::ptr::null_mut(), 0)
            .map_err(|e| HelperError::Io(format!("cannot dismount {}: {e}", v.device)))?;
    }
    let _ = ioctl(FSCTL_ALLOW_EXTENDED_DASD_IO, std::ptr::null_mut(), 0);
    let mut len = GET_LENGTH_INFORMATION { Length: 0 };
    ioctl(
        IOCTL_DISK_GET_LENGTH_INFO,
        (&mut len as *mut GET_LENGTH_INFORMATION).cast(),
        std::mem::size_of::<GET_LENGTH_INFORMATION>() as u32,
    )
    .map_err(|e| HelperError::Io(format!("cannot get the size of {}: {e}", v.device)))?;
    Ok((Aligned::new(file), len.Length.max(0) as u64))
}

#[cfg(not(any(target_os = "macos", target_os = "linux", windows)))]
fn open_device(_: &IapVolume, _: bool) -> Result<(Aligned<std::fs::File>, u64), HelperError> {
    Err(HelperError::Refused("flashing is supported on macOS, Linux and Windows only".into()))
}

/// Writes progress lines to stdout and appends them to the progress file.
struct Sink(Option<std::fs::File>);

impl Sink {
    fn open(path: Option<&Path>) -> Self {
        // Append only to a file the caller created; never create one as root.
        Sink(path.and_then(|p| std::fs::OpenOptions::new().append(true).open(p).ok()))
    }

    fn emit(&mut self, e: &HelperEvent) {
        let line = e.to_line();
        println!("{line}");
        if let Some(f) = &mut self.0 {
            let _ = writeln!(f, "{line}");
            let _ = f.flush();
        }
    }
}

fn run(a: &HelperArgs, emit: &mut dyn FnMut(HelperEvent)) -> Result<HelperEvent, HelperError> {
    let firmware = std::fs::read(&a.firmware)
        .map_err(|e| HelperError::Refused(format!("cannot read {}: {e}", a.firmware.display())))?;
    let name = volume_file_name(&a.firmware).ok_or_else(|| {
        HelperError::Refused("the firmware file name must contain \"F2C23T\" and end in \".bin\"".into())
    })?;
    inspect(&firmware).map_err(|e| HelperError::Refused(format!("{name}: {e}")))?;
    let v = volume::find()
        .map_err(HelperError::Refused)?
        .ok_or_else(|| HelperError::Refused("no FNIRSI IAP volume is attached".into()))?;
    if v.device != a.device {
        return Err(HelperError::Refused(format!("{} is not the FNIRSI IAP volume ({} is)", a.device, v.device)));
    }
    let (mut dev, size) = open_device(&v, a.dry_run)?;
    write_volume(&mut dev, &v.device, size, &name, &firmware, a.dry_run, emit)
}

/// Entry point of `openscope flash-helper …`; the app's `main` calls it with
/// the arguments after the program name (a leading `flash-helper` is skipped)
/// before any GUI starts, and exits with the returned code: 0 written (or dry
/// run), 1 usage, 2 refused (nothing written), 3 device I/O failed.
pub fn helper_main(args: &[String]) -> i32 {
    let a = match HelperArgs::parse(args) {
        Ok(a) => a,
        Err(e) => {
            eprintln!("{e}");
            return e.exit_code();
        }
    };
    let mut sink = Sink::open(a.progress_file.as_deref());
    match run(&a, &mut |e| sink.emit(&e)) {
        Ok(end) => {
            sink.emit(&end);
            0
        }
        Err(e) => {
            sink.emit(&HelperEvent::Error(e.to_string()));
            eprintln!("{e}");
            e.exit_code()
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::fat::tests::iap_volume;
    use crate::image::tests_support::sample_firmware;
    use std::io::Cursor;

    const NAME: &str = "F2C23T-v2026.10.1-u11-HW4.0-08007000.bin";

    /// A device that records every write and can vanish after `fail_after` writes.
    struct Recorder {
        data: Cursor<Vec<u8>>,
        writes: Vec<(u64, usize)>,
        fail_after: Option<usize>,
    }

    impl Read for Recorder {
        fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
            self.data.read(b)
        }
    }

    impl Write for Recorder {
        fn write(&mut self, b: &[u8]) -> io::Result<usize> {
            if self.fail_after == Some(self.writes.len()) {
                #[cfg(unix)]
                return Err(io::Error::from_raw_os_error(libc::ENXIO));
                #[cfg(windows)]
                return Err(io::Error::from_raw_os_error(1167));
            }
            self.writes.push((self.data.position(), b.len()));
            self.data.write(b)
        }
        fn flush(&mut self) -> io::Result<()> {
            Ok(())
        }
    }

    impl Seek for Recorder {
        fn seek(&mut self, p: SeekFrom) -> io::Result<u64> {
            self.data.seek(p)
        }
    }

    fn recorder(fail_after: Option<usize>) -> Recorder {
        Recorder { data: Cursor::new(iap_volume()), writes: Vec::new(), fail_after }
    }

    #[test]
    fn events_round_trip() {
        let events = [
            HelperEvent::Volume { device: "\\\\.\\E:".into(), bytes: 1_048_576, sector: 512 },
            HelperEvent::Volume { device: "/dev/r disk".into(), bytes: 1, sector: 512 },
            HelperEvent::Plan { sectors: 302, runs: vec![(1, 1), (7, 1), (13, 1), (28, 299)] },
            HelperEvent::Write { done: 16, total: 302 },
            HelperEvent::Done { sectors: 302 },
            HelperEvent::DryRun { sectors: 302 },
            HelperEvent::Rebooted { done: 290, total: 302 },
            HelperEvent::Error("refused, nothing written: no FNIRSI IAP volume".into()),
        ];
        for e in events {
            assert_eq!(HelperEvent::parse(&format!("{}\n", e.to_line())), Some(e.clone()), "{}", e.to_line());
        }
        assert_eq!(HelperEvent::Error("a\nb".into()).to_line(), "@openscope-flash error a b");
        assert_eq!(HelperEvent::parse("@openscope-flash write x 3"), None);
        assert_eq!(HelperEvent::parse("hello"), None);
        assert_eq!(HelperEvent::parse("@openscope-flash nope 1"), None);
    }

    #[test]
    fn args_round_trip() {
        let a = HelperArgs {
            device: "/dev/rdisk4".into(),
            firmware: "/tmp/a b/F2C23T.bin".into(),
            progress_file: Some("/tmp/p.log".into()),
            dry_run: true,
        };
        let argv = a.to_args();
        assert_eq!(argv[0], "flash-helper");
        assert_eq!(HelperArgs::parse(&argv).unwrap(), a);
        assert_eq!(HelperArgs::parse(&argv[1..]).unwrap(), a);
        assert_eq!(HelperArgs::parse(&["--device".into()]).unwrap_err().exit_code(), 1);
        assert!(HelperArgs::parse(&["--device".into(), "/dev/sdb".into()]).is_err());
        assert!(HelperArgs::parse(&["--bogus".into()]).is_err());
    }

    #[test]
    fn writes_only_changed_sectors_in_order() {
        let fw = sample_firmware();
        let mut dev = recorder(None);
        let before = dev.data.get_ref().clone();
        let mut events = Vec::new();
        let end = write_volume(&mut dev, "/dev/rdisk9", before.len() as u64, NAME, &fw, false, &mut |e| events.push(e))
            .unwrap();
        let after = dev.data.get_ref().clone();
        let runs = fat::changed_runs(&before, &after, 512);
        let sectors: u64 = runs.iter().map(|r| r.count).sum();
        assert_eq!(end, HelperEvent::Done { sectors });
        let mut fs_copy = after.clone();
        let fs = fatfs::FileSystem::new(Cursor::new(&mut fs_copy[..]), fatfs::FsOptions::new()).unwrap();
        let mut back = Vec::new();
        fs.root_dir().open_file(NAME).unwrap().read_to_end(&mut back).unwrap();
        assert_eq!(back, fw);
        // One sector per write, ascending, exactly the changed sectors.
        let expected: Vec<(u64, usize)> =
            runs.iter().flat_map(|r| (r.start..r.start + r.count).map(|s| (s * 512, 512))).collect();
        assert_eq!(dev.writes, expected);
        let planned = events.iter().find_map(|e| match e {
            HelperEvent::Plan { runs, .. } => Some(runs.clone()),
            _ => None,
        });
        assert_eq!(planned, Some(runs.iter().map(|r| (r.start, r.count)).collect()));
        assert!(matches!(events[0], HelperEvent::Volume { bytes: 1_048_576, sector: 512, .. }));
        assert_eq!(events.last(), Some(&HelperEvent::Write { done: sectors, total: sectors }));
    }

    #[test]
    fn dry_run_writes_nothing() {
        let mut dev = recorder(None);
        let before = dev.data.get_ref().clone();
        let end = write_volume(&mut dev, "x", 1 << 20, NAME, &sample_firmware(), true, &mut |_| {}).unwrap();
        assert!(matches!(end, HelperEvent::DryRun { .. }));
        assert!(dev.writes.is_empty());
        assert_eq!(dev.data.get_ref(), &before);
    }

    #[test]
    fn vanishing_device_counts_as_rebooted() {
        let mut dev = recorder(Some(100));
        let end = write_volume(&mut dev, "x", 1 << 20, NAME, &sample_firmware(), false, &mut |_| {}).unwrap();
        assert!(matches!(end, HelperEvent::Rebooted { done: 100, .. }), "{end:?}");
        // ... but not before the first sector is written.
        let mut dev = recorder(Some(0));
        let err = write_volume(&mut dev, "x", 1 << 20, NAME, &sample_firmware(), false, &mut |_| {}).unwrap_err();
        assert_eq!(err.exit_code(), 3);
    }

    #[test]
    fn refuses_other_devices_without_writing() {
        let fw = sample_firmware();
        // Wrong label.
        let mut dev = recorder(None);
        crate::fat::tests::relabel(dev.data.get_mut(), b"NO NAME    ");
        let err = write_volume(&mut dev, "x", 1 << 20, NAME, &fw, false, &mut |_| {}).unwrap_err();
        assert_eq!(err.exit_code(), 2, "{err}");
        assert!(err.to_string().contains("not \"FNIRSI IAP\""), "{err}");
        assert!(dev.writes.is_empty());
        // A device larger than 4 MB is refused before it is read.
        let mut dev = recorder(None);
        assert_eq!(write_volume(&mut dev, "x", 8 << 20, NAME, &fw, false, &mut |_| {}).unwrap_err().exit_code(), 2);
        // A file system larger than the device.
        let mut dev = recorder(None);
        let err = write_volume(&mut dev, "x", 512 * 1024, NAME, &fw, false, &mut |_| {}).unwrap_err();
        assert!(err.to_string().contains("only"), "{err}");
        assert!(dev.writes.is_empty());
        // Not FAT at all.
        let mut dev = Recorder { data: Cursor::new(vec![0u8; 1 << 20]), writes: Vec::new(), fail_after: None };
        assert_eq!(write_volume(&mut dev, "x", 1 << 20, NAME, &fw, false, &mut |_| {}).unwrap_err().exit_code(), 2);
    }

    #[test]
    fn aligned_io_passes_data_through() {
        let mut dev = Aligned::new(Cursor::new(vec![0u8; 8192]));
        dev.seek(SeekFrom::Start(512)).unwrap();
        dev.write_all(&[7u8; 512]).unwrap();
        dev.flush().unwrap();
        dev.seek(SeekFrom::Start(0)).unwrap();
        let mut back = vec![0u8; 1024];
        dev.read_exact(&mut back).unwrap();
        assert_eq!(&back[..512], &[0u8; 512]);
        assert_eq!(&back[512..], &[7u8; 512]);
        assert_eq!(aligned(&mut Vec::new(), 100).as_ptr() as usize % ALIGN, 0);
    }
}
