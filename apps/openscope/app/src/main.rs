// OpenScope: the desktop companion for the FNIRSI 2C23T running the OpenScope
// firmware, on macOS, Linux and Windows. A main window with the instruments
// and a tray item with the reading and quick controls (it stays when the
// window closes).
mod app;
mod fonts;
mod i18n;
mod i18n_table;
mod model;
mod notify;
mod settings;
mod theme;
mod tray;
mod views;

use eframe::egui;
use openscope_core::session::Session;

fn arg_value(name: &str) -> Option<String> {
    let prefix = format!("--{name}=");
    std::env::args().find_map(|a| a.strip_prefix(&prefix).map(str::to_string))
}

fn has_flag(name: &str) -> bool {
    std::env::args().any(|a| a == format!("--{name}"))
}

fn main() -> eframe::Result {
    // the privileged half of the flasher: same binary, relaunched elevated
    let args: Vec<String> = std::env::args().collect();
    if args.get(1).map(String::as_str) == Some(openscope_flash::HELPER_COMMAND) {
        std::process::exit(openscope_flash::helper_main(&args[1..]));
    }
    let mut settings = settings::Settings::load();
    let lang = arg_value("lang").unwrap_or_else(|| settings.lang.clone());
    if !i18n::set_code(&lang) {
        i18n::set_code(i18n::system_default());
    }
    if has_flag("demo") {
        settings.demo = true;
    }
    let options = app::Options {
        section: arg_value("section").and_then(|s| model::Section::from_arg(&s)),
        snapshot: arg_value("snapshot").map(Into::into),
        delay: arg_value("delay").and_then(|d| d.parse().ok()).unwrap_or(5.0),
        widget_preview: has_flag("menubar-preview"),
    };

    let rt = tokio::runtime::Builder::new_multi_thread()
        .worker_threads(2)
        .enable_all()
        .build()
        .expect("tokio runtime");
    let session = Session::new(rt.handle().clone(), settings.demo);
    session.start_watching();

    let viewport = if options.single_window() {
        egui::ViewportBuilder::default()
            .with_title("OpenScope")
            .with_inner_size([1260.0, 840.0])
            .with_fullsize_content_view(true)
            .with_titlebar_shown(false)
            .with_title_shown(false)
    } else {
        // the root is the tray widget; the main window is a child (app.rs)
        egui::ViewportBuilder::default()
            .with_title("OpenScope")
            .with_inner_size(app::WIDGET_SIZE)
            .with_decorations(false)
            .with_transparent(true)
            .with_resizable(false)
            .with_always_on_top()
            .with_taskbar(false)
    };
    let viewport = match eframe::icon_data::from_png_bytes(include_bytes!("../../packaging/icon.png")) {
        Ok(icon) => viewport.with_icon(std::sync::Arc::new(icon)),
        Err(_) => viewport,
    };
    let native = eframe::NativeOptions { viewport, ..Default::default() };
    let result = eframe::run_native(
        "OpenScope",
        native,
        Box::new(move |cc| {
            let model = model::Model::new(session, cc.egui_ctx.clone(), settings);
            Ok(Box::new(app::App::new(cc, model, options)))
        }),
    );
    drop(rt);
    result
}
