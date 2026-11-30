// Test scripts: a short script runs against the meter and checks readings
// (incoming inspection of a board: supply rails, resistors, signal path).
//
// The script runs on the session's runtime. Readings come straight from the
// session's broadcast: every `expect` subscribes and waits for the next
// reading, so nothing depends on the UI drawing frames. Stop aborts the task
// (dropping a pending wait, sleep or command) and sets the abort flag.
use crate::l;
use crate::model::Model;
use crate::theme::{self, panel, panel_with};
use eframe::egui::{self, RichText};
use openscope_core::analysis::test_script::{
    self, ScriptContext, ScriptReading, ScriptRun, ScriptStepResult, StepStatus,
};
use openscope_core::session::{Session, SessionEvent};
use std::future::Future;
use std::pin::Pin;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::time::Duration;
use tokio::sync::broadcast::error::RecvError;
use tokio::task::JoinHandle;

pub const EXAMPLE: &str = "# Приклад: шина 5 В і підтяжка 10 кОм
note \"плата на перевірці\"
mode DCV
wait 1s
expect 4.9..5.1 V within 3s

mode RES
expect 10k ±5% Ω within 4s

# сигнальний тракт: генератор на CH1
gen wave SINE
gen freq 1k
gen amp 1.0
gen out on
wait 300ms
gen out off";

const SYNTAX: &str = "mode DCV | ACV | RES | …
screen DMM | SCOPE | GEN
wait 500ms | 2s
expect 4.9..5.1 V
expect 10k ±1% Ω within 3s
expect OPEN
gen wave SINE | freq 1k
gen amp 2.5 | duty 50 | out on
key F1 [long]
send <command>
note \"text\"
# comment";

/// Results shared with the running script.
#[derive(Default)]
struct Shared {
    results: Vec<ScriptStepResult>,
    /// Set when the run finished by itself.
    finished: Option<ScriptRun>,
}

struct Running {
    task: JoinHandle<()>,
    abort: Arc<AtomicBool>,
}

/// What the section keeps between frames (stored in `Model`).
#[derive(Default)]
pub struct TestsState {
    shared: Arc<Mutex<Shared>>,
    results: Vec<ScriptStepResult>,
    summary: Option<ScriptRun>,
    running: Option<Running>,
}

impl TestsState {
    /// Picks up what the script did since the last frame.
    fn sync(&mut self) {
        let mut sh = self.shared.lock().unwrap();
        self.results = sh.results.clone();
        if let Some(run) = sh.finished.take() {
            self.results = run.results.clone();
            sh.results = run.results.clone();
            self.summary = Some(run);
            self.running = None;
        }
    }

    fn stop(&mut self) {
        let Some(r) = self.running.take() else { return };
        r.abort.store(true, Ordering::Relaxed);
        r.task.abort();
        let sh = self.shared.lock().unwrap();
        self.results = sh.results.clone();
        let passed = self
            .results
            .iter()
            .filter(|r| r.status == StepStatus::Pass)
            .count();
        let failed = self
            .results
            .iter()
            .filter(|r| matches!(r.status, StepStatus::Fail | StepStatus::Error))
            .count();
        self.summary = Some(ScriptRun {
            passed,
            failed,
            results: self.results.clone(),
        });
    }
}

/// The next reading from the session, waiting at most `ms`.
fn next_reading(
    session: &Session,
    ms: f64,
) -> Pin<Box<dyn Future<Output = Option<ScriptReading>> + Send>> {
    let mut rx = session.subscribe();
    Box::pin(async move {
        let wait = async {
            loop {
                match rx.recv().await {
                    Ok(SessionEvent::Reading(r, _)) => {
                        return Some(ScriptReading::from_reading(&r))
                    }
                    Ok(SessionEvent::Lost) | Err(RecvError::Lagged(_)) => continue,
                    Err(RecvError::Closed) => return None,
                }
            }
        };
        tokio::time::timeout(Duration::from_secs_f64(ms.max(1.0) / 1000.0), wait)
            .await
            .ok()
            .flatten()
    })
}

fn start(model: &mut Model) {
    model.tests.stop();
    let parsed = test_script::parse(&model.settings.test_script);
    if !parsed.errors.is_empty() {
        return;
    }
    let shared = Arc::new(Mutex::new(Shared::default()));
    model.tests.shared = shared.clone();
    model.tests.results.clear();
    model.tests.summary = None;
    let abort = Arc::new(AtomicBool::new(false));
    let session = model.session.clone();
    let flag = abort.clone();
    let ctx = ScriptContext::new(Arc::new(session.runner()), move |ms| {
        next_reading(&session, ms)
    })
    .with_abort(move || flag.load(Ordering::Relaxed));
    let repaint = model.ctx.clone();
    let task = model.session.spawn(async move {
        let sh = shared.clone();
        let rp = repaint.clone();
        let run = test_script::run(&parsed.steps, &ctx, move |r| {
            sh.lock().unwrap().results.push(r.clone());
            rp.request_repaint();
        })
        .await;
        shared.lock().unwrap().finished = Some(run);
        repaint.request_repaint();
    });
    model.tests.running = Some(Running { task, abort });
}

fn status_color(ui: &egui::Ui, s: StepStatus) -> egui::Color32 {
    match s {
        StepStatus::Pass => theme::GREEN,
        StepStatus::Fail | StepStatus::Error => theme::RED,
        StepStatus::Skipped => theme::secondary(ui),
        StepStatus::Done => ui.visuals().text_color(),
    }
}

pub fn ui(ui: &mut egui::Ui, model: &mut Model) {
    model.tests.sync();
    let side = 280.0;
    ui.horizontal_top(|ui| {
        let left = (ui.available_width() - side - 14.0).max(400.0);
        ui.vertical(|ui| {
            ui.set_width(left);
            script_panel(ui, model);
            ui.add_space(6.0);
            results_panel(ui, model);
        });
        ui.add_space(6.0);
        ui.vertical(|ui| {
            ui.set_width(side);
            panel(ui, Some(l!("Синтаксис", "Syntax")), |ui| {
                ui.add(
                    egui::Label::new(RichText::new(SYNTAX).font(theme::digits(12.0)))
                        .selectable(true),
                );
            });
        });
    });
}

fn script_panel(ui: &mut egui::Ui, model: &mut Model) {
    let parsed = test_script::parse(&model.settings.test_script);
    let running = model.tests.running.is_some();
    let can_run = model.st.connected() && parsed.errors.is_empty();
    let shortcut = egui::KeyboardShortcut::new(
        egui::Modifiers::COMMAND | egui::Modifiers::SHIFT,
        egui::Key::R,
    );
    if !running && can_run && ui.ctx().input_mut(|i| i.consume_shortcut(&shortcut)) {
        start(model);
    }
    let mut clicked_run = false;
    let mut clicked_stop = false;
    panel_with(
        ui,
        Some(l!("Сценарій", "Script")),
        |ui| {
            if running {
                clicked_stop = ui.button(l!("Зупинити", "Stop")).clicked();
            } else {
                let b = egui::Button::new(
                    RichText::new(l!("Запустити", "Run"))
                        .strong()
                        .color(egui::Color32::BLACK),
                )
                .fill(theme::ORANGE);
                clicked_run = ui
                    .add_enabled(can_run, b)
                    .on_hover_text(ui.ctx().format_shortcut(&shortcut))
                    .clicked();
            }
        },
        |ui| {
            let edit = egui::TextEdit::multiline(&mut model.settings.test_script)
                .font(theme::digits(13.0))
                .code_editor()
                .desired_rows(14)
                .desired_width(f32::INFINITY);
            let resp = ui.add_enabled(!running, edit);
            if resp.lost_focus() {
                model.settings.save();
            }
            for e in &parsed.errors {
                ui.label(
                    RichText::new(format!("{}{}: {}", l!("Рядок ", "Line "), e.line, e.msg))
                        .small()
                        .color(theme::RED),
                );
            }
        },
    );
    if clicked_stop {
        model.tests.stop();
    }
    if clicked_run {
        model.settings.save();
        start(model);
    }
}

fn results_panel(ui: &mut egui::Ui, model: &mut Model) {
    let mut save = false;
    let empty = model.tests.results.is_empty();
    panel_with(
        ui,
        Some(l!("Результати", "Results")),
        |ui| {
            save = ui
                .add_enabled(!empty, egui::Button::new(l!("Звіт CSV", "CSV report")))
                .clicked();
            if let Some(s) = &model.tests.summary {
                let color = if s.failed == 0 {
                    theme::GREEN
                } else {
                    theme::RED
                };
                ui.label(
                    RichText::new(format!("✓ {}   ✗ {}", s.passed, s.failed))
                        .font(theme::digits(13.0))
                        .color(color),
                );
            } else if model.tests.running.is_some() {
                ui.spinner();
            }
        },
        |ui| {
            ui.set_min_height(220.0);
            egui::Grid::new("test_results")
                .striped(true)
                .num_columns(4)
                .spacing([14.0, 6.0])
                .show(ui, |ui| {
                    let head = |ui: &mut egui::Ui, t: &str| {
                        ui.label(
                            RichText::new(t)
                                .small()
                                .strong()
                                .color(theme::secondary(ui)),
                        );
                    };
                    head(ui, "#");
                    head(ui, l!("Крок", "Step"));
                    head(ui, l!("Стан", "Status"));
                    head(ui, l!("Деталі", "Detail"));
                    ui.end_row();
                    for r in &model.tests.results {
                        ui.label(RichText::new(r.line.to_string()).font(theme::digits(12.5)));
                        ui.label(RichText::new(&r.src).font(theme::digits(12.5)));
                        ui.label(
                            RichText::new(r.status.as_str().to_uppercase())
                                .strong()
                                .color(status_color(ui, r.status)),
                        );
                        ui.add(egui::Label::new(&r.detail).wrap());
                        ui.end_row();
                    }
                });
        },
    );
    if save {
        let device = model
            .st
            .idn
            .as_ref()
            .map(|i| i.version.clone())
            .unwrap_or_default();
        let date = iso_now();
        let csv = test_script::report_csv(
            &model.tests.results,
            &[("device", &device), ("date", &date)],
        );
        model.save_file(csv.into_bytes(), "test-report.csv", &["csv"]);
    }
}

/// The current UTC time as ISO 8601 ("2026-11-30T12:34:56Z").
fn iso_now() -> String {
    let secs = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map_or(0, |d| d.as_secs()) as i64;
    let (days, rem) = (secs.div_euclid(86_400), secs.rem_euclid(86_400));
    // civil-from-days (Howard Hinnant)
    let z = days + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let y = yoe + era * 400 + i64::from(m <= 2);
    format!(
        "{y:04}-{m:02}-{d:02}T{:02}:{:02}:{:02}Z",
        rem / 3600,
        rem % 3600 / 60,
        rem % 60
    )
}
