// Starting the flash helper with administrator rights and following its
// progress file:
//   macOS   osascript `do shell script … with administrator privileges`: the
//           system authorization dialog asks for an administrator password.
//   Linux   pkexec: the desktop's polkit agent asks for the user's (or an
//           administrator's) password.
//   Windows ShellExecuteExW with the "runas" verb: the UAC prompt ("Do you
//           want to allow this app to make changes to your device?").
// Already running as root (macOS/Linux), the helper is started directly.
use crate::helper::HelperEvent;
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};

/// What the macOS authorization dialog says.
pub const PROMPT: &str =
    "OpenScope needs administrator rights to write the new firmware to the meter's FNIRSI IAP volume.";

/// POSIX single-quote quoting: `it's` -> `'it'\''s'`.
pub fn shell_quote(s: &str) -> String {
    format!("'{}'", s.replace('\'', "'\\''"))
}

/// Arguments joined into one `sh` command line, each quoted.
pub fn shell_join(argv: &[String]) -> String {
    argv.iter().map(|a| shell_quote(a)).collect::<Vec<_>>().join(" ")
}

/// An AppleScript string literal.
pub fn applescript_string(s: &str) -> String {
    format!("\"{}\"", s.replace('\\', "\\\\").replace('"', "\\\""))
}

/// The AppleScript that runs `argv` as root after the authorization dialog.
pub fn osascript_source(argv: &[String]) -> String {
    format!(
        "do shell script {} with prompt {} with administrator privileges",
        applescript_string(&shell_join(argv)),
        applescript_string(PROMPT)
    )
}

/// Quotes one argument so CommandLineToArgvW / the MSVC runtime read it back
/// unchanged.
pub fn windows_quote(arg: &str) -> String {
    if !arg.is_empty() && !arg.contains([' ', '\t', '\n', '\u{b}', '"']) {
        return arg.to_string();
    }
    let mut out = String::from('"');
    let mut backslashes = 0;
    for c in arg.chars() {
        if c == '\\' {
            backslashes += 1;
            continue;
        }
        let n = if c == '"' { backslashes * 2 + 1 } else { backslashes };
        out.extend(std::iter::repeat_n('\\', n));
        out.push(c);
        backslashes = 0;
    }
    out.extend(std::iter::repeat_n('\\', backslashes * 2));
    out.push('"');
    out
}

/// Arguments joined into a Windows command line (without the program).
pub fn windows_command_line(args: &[String]) -> String {
    args.iter().map(|a| windows_quote(a)).collect::<Vec<_>>().join(" ")
}

/// Reads the helper's progress file as it grows.
pub(crate) struct ProgressReader {
    path: PathBuf,
    offset: u64,
    partial: Vec<u8>,
}

impl ProgressReader {
    pub(crate) fn new(path: &Path) -> Self {
        ProgressReader { path: path.to_path_buf(), offset: 0, partial: Vec::new() }
    }

    /// Events from the lines completed since the last call.
    pub(crate) fn poll(&mut self) -> Vec<HelperEvent> {
        let Ok(mut f) = std::fs::File::open(&self.path) else { return Vec::new() };
        let mut fresh = Vec::new();
        if f.seek(SeekFrom::Start(self.offset)).is_err() || f.read_to_end(&mut fresh).is_err() {
            return Vec::new();
        }
        self.offset += fresh.len() as u64;
        self.partial.extend(fresh);
        let mut events = Vec::new();
        while let Some(nl) = self.partial.iter().position(|b| *b == b'\n') {
            let line: Vec<u8> = self.partial.drain(..=nl).collect();
            events.extend(HelperEvent::parse(&String::from_utf8_lossy(&line)));
        }
        events
    }
}

/// How the elevated helper ended.
#[derive(Debug, Clone, PartialEq, Eq)]
pub(crate) enum HelperExit {
    /// It ran; exit code (if any) and what it (or the launcher) wrote to stderr.
    Exited(Option<i32>, String),
    /// The user dismissed the authorization prompt.
    Cancelled,
    /// Authorization failed (wrong password, not allowed). Windows reports a
    /// failed UAC prompt as cancelled.
    #[cfg_attr(windows, allow(dead_code))]
    Denied,
    /// The launcher could not be started.
    LaunchFailed(String),
}

/// Runs `exe args…` with administrator rights, calling `on_event` for every
/// progress line it appends to `progress` (an existing file). Blocks until the
/// helper exits; returns all events and how it ended.
pub(crate) fn run_elevated(
    exe: &Path,
    args: &[String],
    progress: &Path,
    on_event: &mut dyn FnMut(&HelperEvent),
) -> (Vec<HelperEvent>, HelperExit) {
    let mut reader = ProgressReader::new(progress);
    let mut events = Vec::new();
    let mut pump = |events: &mut Vec<HelperEvent>| {
        for e in reader.poll() {
            on_event(&e);
            events.push(e);
        }
    };
    let exit = platform::run(exe, args, &mut || pump(&mut events));
    pump(&mut events);
    (events, exit)
}

#[cfg(unix)]
mod platform {
    use super::HelperExit;
    use std::path::Path;
    use std::process::{Child, Command, Stdio};
    use std::time::Duration;

    fn wait(mut child: Child, tick: &mut dyn FnMut()) -> (Option<i32>, String) {
        let code = loop {
            tick();
            match child.try_wait() {
                Ok(Some(status)) => break status.code(),
                Ok(None) => std::thread::sleep(Duration::from_millis(100)),
                Err(_) => break None,
            }
        };
        let mut err = String::new();
        if let Some(mut s) = child.stderr.take() {
            let _ = std::io::Read::read_to_string(&mut s, &mut err);
        }
        (code, err)
    }

    fn spawn(cmd: &mut Command) -> std::io::Result<Child> {
        cmd.stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::piped()).spawn()
    }

    pub(super) fn run(exe: &Path, args: &[String], tick: &mut dyn FnMut()) -> HelperExit {
        // SAFETY: geteuid has no preconditions.
        if unsafe { libc::geteuid() } == 0 {
            return match spawn(Command::new(exe).args(args)) {
                Ok(child) => {
                    let (code, err) = wait(child, tick);
                    HelperExit::Exited(code, err)
                }
                Err(e) => HelperExit::LaunchFailed(format!("{}: {e}", exe.display())),
            };
        }
        elevated(exe, args, tick)
    }

    #[cfg(target_os = "macos")]
    fn elevated(exe: &Path, args: &[String], tick: &mut dyn FnMut()) -> HelperExit {
        let mut argv = vec![exe.to_string_lossy().into_owned()];
        argv.extend(args.iter().cloned());
        let script = super::osascript_source(&argv);
        match spawn(Command::new("/usr/bin/osascript").arg("-e").arg(script)) {
            Ok(child) => match wait(child, tick) {
                // "User canceled. (-128)"
                (_, err) if err.contains("(-128)") => HelperExit::Cancelled,
                // "The administrator user name or password was incorrect. (-60005)"
                (_, err) if err.contains("(-60005)") => HelperExit::Denied,
                (code, err) => HelperExit::Exited(code, err),
            },
            Err(e) => HelperExit::LaunchFailed(format!("osascript: {e}")),
        }
    }

    #[cfg(not(target_os = "macos"))]
    fn elevated(exe: &Path, args: &[String], tick: &mut dyn FnMut()) -> HelperExit {
        match spawn(Command::new("pkexec").arg(exe).args(args)) {
            Ok(child) => match wait(child, tick) {
                // pkexec: 126 = the dialog was dismissed, 127 = not authorized.
                (Some(126), _) => HelperExit::Cancelled,
                (Some(127), _) => HelperExit::Denied,
                (code, err) => HelperExit::Exited(code, err),
            },
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => {
                HelperExit::LaunchFailed("pkexec not found: install polkit, or run the flasher as root".into())
            }
            Err(e) => HelperExit::LaunchFailed(format!("pkexec: {e}")),
        }
    }
}

#[cfg(windows)]
mod platform {
    use super::HelperExit;
    use crate::volume::windows::wide;
    use std::path::Path;
    use windows_sys::Win32::Foundation::{CloseHandle, GetLastError, ERROR_CANCELLED, WAIT_TIMEOUT};
    use windows_sys::Win32::System::Threading::{GetExitCodeProcess, WaitForSingleObject};
    use windows_sys::Win32::UI::Shell::{
        ShellExecuteExW, SEE_MASK_FLAG_NO_UI, SEE_MASK_NOASYNC, SEE_MASK_NOCLOSEPROCESS, SHELLEXECUTEINFOW,
    };
    use windows_sys::Win32::UI::WindowsAndMessaging::SW_HIDE;

    pub(super) fn run(exe: &Path, args: &[String], tick: &mut dyn FnMut()) -> HelperExit {
        let file = wide(&exe.to_string_lossy());
        let params = wide(&super::windows_command_line(args));
        let verb = wide("runas");
        let mut info = SHELLEXECUTEINFOW {
            cbSize: std::mem::size_of::<SHELLEXECUTEINFOW>() as u32,
            fMask: SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI,
            lpVerb: verb.as_ptr(),
            lpFile: file.as_ptr(),
            lpParameters: params.as_ptr(),
            nShow: SW_HIDE,
            ..Default::default()
        };
        // SAFETY: `info` is initialised and its strings outlive the call.
        if unsafe { ShellExecuteExW(&mut info) } == 0 {
            // SAFETY: no preconditions.
            let err = unsafe { GetLastError() };
            if err == ERROR_CANCELLED {
                return HelperExit::Cancelled;
            }
            return HelperExit::LaunchFailed(std::io::Error::from_raw_os_error(err as i32).to_string());
        }
        let process = info.hProcess;
        if process.is_null() {
            return HelperExit::LaunchFailed("no process handle from ShellExecuteExW".into());
        }
        loop {
            tick();
            // SAFETY: `process` is a valid handle until CloseHandle below.
            if unsafe { WaitForSingleObject(process, 100) } != WAIT_TIMEOUT {
                break;
            }
        }
        let mut code = 0u32;
        // SAFETY: as above; the handle is closed exactly once.
        let ok = unsafe { GetExitCodeProcess(process, &mut code) } != 0;
        unsafe { CloseHandle(process) };
        HelperExit::Exited(ok.then_some(code as i32), String::new())
    }
}

#[cfg(not(any(unix, windows)))]
mod platform {
    use super::HelperExit;
    use std::path::Path;

    pub(super) fn run(_: &Path, _: &[String], _: &mut dyn FnMut()) -> HelperExit {
        HelperExit::LaunchFailed("flashing is supported on macOS, Linux and Windows only".into())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn shell_quoting() {
        assert_eq!(shell_quote("it's"), r"'it'\''s'");
        assert_eq!(shell_quote(""), "''");
        assert_eq!(shell_join(&["/a b/openscope".into(), "$(x)".into()]), "'/a b/openscope' '$(x)'");
    }

    #[test]
    fn applescript_quoting() {
        assert_eq!(applescript_string(r#"a "b" \c"#), r#""a \"b\" \\c""#);
        let src =
            osascript_source(&["/Apps/Open Scope.app/x".into(), "flash-helper".into(), r#"/tmp/it's "q"\.bin"#.into()]);
        assert_eq!(
            src,
            format!(
                r#"do shell script "'/Apps/Open Scope.app/x' 'flash-helper' '/tmp/it'\\''s \"q\"\\.bin'" with prompt {} with administrator privileges"#,
                applescript_string(PROMPT)
            )
        );
    }

    /// Runs the generated AppleScript through osascript without privileges:
    /// `quoted form` would be identical, and the shell sees the exact argv.
    #[cfg(target_os = "macos")]
    #[test]
    fn applescript_quoting_survives_osascript() {
        let tricky = r#"it's "q" \n $(rm) `x` ;|&"#.to_string();
        let script = format!(
            "do shell script {}",
            applescript_string(&shell_join(&["printf".into(), "%s".into(), tricky.clone()]))
        );
        let out = std::process::Command::new("/usr/bin/osascript").arg("-e").arg(script).output().unwrap();
        assert!(out.status.success(), "{}", String::from_utf8_lossy(&out.stderr));
        assert_eq!(String::from_utf8_lossy(&out.stdout).trim_end_matches('\n'), tricky);
    }

    #[test]
    fn windows_quoting() {
        assert_eq!(windows_quote(r"\\.\E:"), r"\\.\E:");
        assert_eq!(windows_quote(""), r#""""#);
        assert_eq!(windows_quote("a b"), r#""a b""#);
        assert_eq!(windows_quote(r"C:\a b\"), r#""C:\a b\\""#);
        assert_eq!(windows_quote(r#"say "hi""#), r#""say \"hi\"""#);
        assert_eq!(windows_quote(r#"a\"b"#), r#""a\\\"b""#);
        assert_eq!(
            windows_command_line(&["flash-helper".into(), r"C:\Users\A B\fw.bin".into()]),
            r#"flash-helper "C:\Users\A B\fw.bin""#
        );
    }

    #[test]
    fn progress_reader_follows_the_file() {
        let path = std::env::temp_dir().join(format!("openscope-progress-test-{}", std::process::id()));
        std::fs::write(&path, "").unwrap();
        let mut r = ProgressReader::new(&path);
        assert!(r.poll().is_empty());
        let w = HelperEvent::Write { done: 16, total: 32 };
        std::fs::write(&path, format!("noise\n{}\n@openscope-flash do", w.to_line())).unwrap();
        assert_eq!(r.poll(), vec![w]);
        let mut f = std::fs::OpenOptions::new().append(true).open(&path).unwrap();
        std::io::Write::write_all(&mut f, b"ne 32\n").unwrap();
        assert_eq!(r.poll(), vec![HelperEvent::Done { sectors: 32 }]);
        let _ = std::fs::remove_file(&path);
    }
}
