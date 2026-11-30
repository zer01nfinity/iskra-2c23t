// Desktop notifications and the alarm sound, on each OS's own terms.

/// A system notification (Notification Center, freedesktop, Windows toasts).
pub fn notify(title: &str, body: &str) {
    let (title, body) = (title.to_string(), body.to_string());
    // some backends block while the notification is delivered
    std::thread::spawn(move || {
        let _ = notify_rust::Notification::new().summary(&title).body(&body).appname("OpenScope").show();
    });
}

/// A short alert sound without an audio stack of our own.
pub fn alarm_sound() {
    std::thread::spawn(|| {
        #[cfg(target_os = "macos")]
        let _ = std::process::Command::new("afplay").arg("/System/Library/Sounds/Funk.aiff").status();
        #[cfg(target_os = "linux")]
        {
            let ok = std::process::Command::new("canberra-gtk-play")
                .args(["-i", "dialog-warning"])
                .status()
                .is_ok_and(|s| s.success());
            if !ok {
                let _ = std::process::Command::new("paplay")
                    .arg("/usr/share/sounds/freedesktop/stereo/dialog-warning.oga")
                    .status();
            }
        }
        #[cfg(windows)]
        unsafe {
            windows_sys::Win32::System::Diagnostics::Debug::MessageBeep(
                windows_sys::Win32::UI::WindowsAndMessaging::MB_ICONEXCLAMATION,
            );
        }
    });
}
