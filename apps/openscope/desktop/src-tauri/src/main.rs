// The `openscope` binary: the desktop app, or (relaunched with elevated
// rights by the flasher) the raw-disk helper.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

fn main() {
    let args: Vec<String> = std::env::args().collect();
    if args.get(1).map(String::as_str) == Some(openscope_flash::HELPER_COMMAND) {
        std::process::exit(openscope_flash::helper_main(&args[1..]));
    }
    openscope_desktop::run();
}
