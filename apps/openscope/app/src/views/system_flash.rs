// Firmware update in the System section: pick an image, check it, confirm,
// then flash on a background thread with openscope-flash (the meter restarts
// into its bootloader by itself when it can; the raw write runs elevated
// after the OS's administrator prompt). Never copies the file to the drive.
use crate::model::Model;
use crate::theme;
use crate::{i18n, l};
use eframe::egui::{self, RichText};
use openscope_flash::{FirmwareInfo, FlashOptions, FlashReport, Stage};
use std::path::PathBuf;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::time::Duration;

struct Picked {
    path: PathBuf,
    file: String,
    info: FirmwareInfo,
}

#[derive(Default)]
struct Progress {
    stage: Option<Stage>,
    /// What happens before the flasher runs (asking the meter to restart).
    note: Option<String>,
    result: Option<Result<FlashReport, String>>,
}

struct Job {
    progress: Arc<Mutex<Progress>>,
    cancel: Arc<AtomicBool>,
}

#[derive(Default)]
pub struct FirmwareState {
    picked: Option<Picked>,
    confirm: bool,
    job: Option<Job>,
}

fn stage_text(s: &Stage) -> String {
    match s {
        Stage::CheckingImage => l!("Перевіряю образ…", "Checking the firmware image…").into(),
        Stage::WaitingForBootloader { remaining_s } => i18n::fill(
            l!(
                "Чекаю на завантажувач приладу (залишилось %d с). Якщо нічого не відбувається: вимкніть прилад, затисніть MENU і натисніть живлення.",
                "Waiting for the meter's bootloader (%d s left). If nothing happens: power off, hold MENU and press Power."
            ),
            &[remaining_s],
        ),
        Stage::BootloaderFound(v) => i18n::fill(
            l!("Знайдено диск завантажувача: %@ (%d байт).", "Bootloader volume found: %@ (%d bytes)."),
            &[&v.device, &v.size],
        ),
        Stage::Authorizing => l!("Чекаю на дозвіл адміністратора…", "Waiting for administrator approval…").into(),
        Stage::Writing { done, total } => i18n::fill(
            l!("Запис прошивки: %d з %d секторів…", "Writing firmware: %d of %d sectors…"),
            &[done, total],
        ),
        Stage::WaitingForMeter => {
            l!("Записано. Чекаю, поки прилад перезапуститься…", "Written. Waiting for the meter to restart…").into()
        }
        Stage::Finished => l!("Готово.", "Done.").into(),
    }
}

fn pick(model: &mut Model) {
    let Some(path) = rfd::FileDialog::new()
        .add_filter("BIN", &["bin"])
        .pick_file()
    else {
        return;
    };
    model.system.firmware.job = None;
    match openscope_flash::check_image(&path) {
        Ok((_, info)) => {
            let file = path
                .file_name()
                .map(|n| n.to_string_lossy().into_owned())
                .unwrap_or_default();
            model.system.firmware.picked = Some(Picked { path, file, info });
        }
        Err(e) => {
            model.system.firmware.picked = None;
            model.flash(&e.to_string(), true);
        }
    }
}

/// Starts flashing `path` on a thread. OPENSCOPE_FLASH_DRY_RUN=1 plans the
/// write without writing (and leaves a connected meter alone).
fn start(model: &mut Model, path: PathBuf) {
    let dry_run = std::env::var_os("OPENSCOPE_FLASH_DRY_RUN").is_some_and(|v| v == "1");
    let progress = Arc::new(Mutex::new(Progress::default()));
    let cancel = Arc::new(AtomicBool::new(false));
    let mut opts = FlashOptions {
        dry_run,
        cancel: Some(cancel.clone()),
        ..Default::default()
    };
    if dry_run {
        opts.bootloader_timeout = Duration::from_secs(10);
    }
    let session = model.session.clone();
    let (connected, demo, bootloader) = (
        model.st.connected(),
        model.st.demo,
        model.st.caps.bootloader,
    );
    let ctx = model.ctx.clone();
    let p = progress.clone();
    std::thread::spawn(move || {
        let set_note = |text: Option<String>| {
            p.lock().unwrap().note = text;
            ctx.request_repaint();
        };
        // the session must not grab the meter while it restarts and flashes
        session.stop_watching();
        if connected && !demo && !dry_run {
            if bootloader {
                set_note(Some(
                    l!(
                        "Прилад перезапускається в режим оновлення…",
                        "The meter restarts into update mode…"
                    )
                    .into(),
                ));
                if let Err(e) = session.runtime().block_on(session.enter_bootloader()) {
                    set_note(Some(e.to_string()));
                }
            } else {
                // older firmware: the user starts the bootloader by hand
                session.runtime().block_on(session.disconnect());
            }
        }
        let result = openscope_flash::flash(&path, opts, |stage| {
            let mut g = p.lock().unwrap();
            g.note = None;
            g.stage = Some(stage);
            drop(g);
            ctx.request_repaint();
        });
        session.start_watching();
        p.lock().unwrap().result = Some(result.map_err(|e| e.to_string()));
        ctx.request_repaint();
    });
    model.system.firmware.job = Some(Job { progress, cancel });
}

pub fn panel(ui: &mut egui::Ui, model: &mut Model) {
    use theme::panel;
    let busy = model
        .system
        .firmware
        .job
        .as_ref()
        .is_some_and(|j| j.progress.lock().unwrap().result.is_none());
    let mut choose = false;
    let mut flash = false;
    let mut cancel = false;
    let mut close = false;
    panel(
        ui,
        Some(l!("Оновлення прошивки", "Firmware update")),
        |ui| {
            ui.label(
            RichText::new(l!(
                "Вибір образу з перевіркою (вектор скидання, стек, адреса, версія). Прилад сам перейде в режим оновлення, система попросить пароль адміністратора.",
                "Pick an image (reset vector, stack, base and version are checked). The meter enters update mode by itself; the system asks for an administrator password."
            ))
            .small()
            .color(theme::secondary(ui)),
        );
            let fw = &model.system.firmware;
            ui.horizontal(|ui| {
                choose = ui
                    .add_enabled(
                        !busy,
                        egui::Button::new(l!("Вибрати образ…", "Choose image…")),
                    )
                    .clicked();
                if let Some(p) = &fw.picked {
                    ui.add(egui::Label::new(RichText::new(&p.file).small()).truncate());
                }
            });
            if let Some(p) = &fw.picked {
                let i = &p.info;
                let version = if i.version.is_empty() {
                    "—"
                } else {
                    i.version.as_str()
                };
                ui.label(
                    RichText::new(format!(
                        "{version} · {} · base 0x{:X} · {} KB",
                        i.hw,
                        i.base,
                        i.size / 1024
                    ))
                    .font(theme::digits(11.5)),
                );
                let b = egui::Button::new(
                    RichText::new(l!("Прошити", "Flash"))
                        .strong()
                        .color(egui::Color32::BLACK),
                )
                .fill(theme::ORANGE);
                flash = ui.add_enabled(!busy, b).clicked();
            }
            if let Some(job) = &fw.job {
                let g = job.progress.lock().unwrap();
                if let Some(note) = &g.note {
                    ui.label(note);
                }
                if let Some(stage) = &g.stage {
                    if g.result.is_none() {
                        if let Stage::Writing { done, total } = stage {
                            let f = if *total == 0 {
                                0.0
                            } else {
                                *done as f32 / *total as f32
                            };
                            ui.add(egui::ProgressBar::new(f).show_percentage());
                        }
                        ui.horizontal(|ui| {
                            ui.spinner();
                            ui.add(egui::Label::new(stage_text(stage)).wrap());
                        });
                    }
                }
                match &g.result {
                    None => {
                        let waiting = matches!(
                            g.stage,
                            None | Some(Stage::CheckingImage | Stage::WaitingForBootloader { .. })
                        );
                        if waiting {
                            cancel = ui.button(l!("Скасувати", "Cancel")).clicked();
                        }
                    }
                    Some(Ok(report)) => {
                        ui.label(RichText::new(report.to_string()).color(theme::GREEN));
                        close = ui.small_button("OK").clicked();
                    }
                    Some(Err(e)) => {
                        ui.label(RichText::new(e).color(theme::RED));
                        close = ui.small_button("OK").clicked();
                    }
                }
            }
        },
    );
    if choose {
        pick(model);
    }
    if flash {
        model.system.firmware.confirm = true;
    }
    if cancel {
        if let Some(j) = &model.system.firmware.job {
            j.cancel.store(true, Ordering::Relaxed);
        }
    }
    if close {
        model.system.firmware.job = None;
    }
    if busy {
        ui.ctx().request_repaint_after(Duration::from_millis(500));
    }
    confirm_dialog(ui, model);
}

fn confirm_dialog(ui: &mut egui::Ui, model: &mut Model) {
    if !model.system.firmware.confirm {
        return;
    }
    let Some(p) = &model.system.firmware.picked else {
        model.system.firmware.confirm = false;
        return;
    };
    let self_boot = model.st.connected() && !model.st.demo && model.st.caps.bootloader;
    let file = p.file.clone();
    let path = p.path.clone();
    let mut go = false;
    let mut close = false;
    let modal = egui::Modal::new(egui::Id::unique("confirm_flash")).show(ui.ctx(), |ui| {
        ui.set_max_width(440.0);
        ui.label(RichText::new(l!("Прошити прилад?", "Flash the meter?")).size(17.0).strong());
        ui.label(RichText::new(&file).font(theme::digits(12.0)));
        ui.add_space(4.0);
        ui.label(l!(
            "Прилад перейде в режим оновлення (завантажувач), образ буде записано на його диск FNIRSI IAP, після чого прилад перезапуститься з новою прошивкою.",
            "The meter restarts into its bootloader, the image is written to its FNIRSI IAP drive, and the meter restarts with the new firmware."
        ));
        if !self_boot {
            ui.label(RichText::new(l!(
                "Прилад не може сам перейти в режим оновлення: вимкніть його, затисніть MENU і натисніть живлення (USB підключено).",
                "The meter cannot enter update mode by itself: power it off, hold MENU and press Power with USB connected."
            ))
            .color(theme::YELLOW));
        }
        ui.label(l!(
            "Система попросить пароль адміністратора (macOS, Linux) або підтвердження UAC (Windows): без нього запис на диск неможливий.",
            "The system will ask for an administrator password (macOS, Linux) or a UAC confirmation (Windows): writing to the drive needs it."
        ));
        ui.label(RichText::new(l!("Не від'єднуйте USB під час запису.", "Do not unplug USB while writing.")).strong());
        ui.add_space(8.0);
        ui.horizontal(|ui| {
            let b = egui::Button::new(RichText::new(l!("Прошити", "Flash")).strong().color(egui::Color32::BLACK))
                .fill(theme::ORANGE);
            go = ui.add(b).clicked();
            close = ui.button(l!("Скасувати", "Cancel")).clicked();
        });
    });
    if go {
        model.system.firmware.confirm = false;
        start(model, path);
    } else if close || modal.should_close() {
        model.system.firmware.confirm = false;
    }
}
