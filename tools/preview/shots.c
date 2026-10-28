// Host renders of the complete UI (all ui_*.c modules + the real display and
// font code): `make -C tools/preview shots` writes docs/img/*.png, used by the
// user manual. Hardware below the UI is replaced by the stubs in this file.
#include "../../tests/ui_unity.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- hardware stubs ---------------------------------------------------------
void fpga_init_once(void) {}
uint8_t fpga_ready(void) { return 1; }
void fpga_write_generator_timing(uint32_t word) { (void)word; }
void fpga_write_scope_timing(uint32_t span) { (void)span; }
void fpga_write_signal_buffer(const uint8_t *data, uint16_t len) { (void)data; (void)len; }
void dmm_pause(void) {}
void dmm_hw4_set_mode_gate(uint8_t active) { (void)active; }
void dmm_reenter(uint8_t mode) { (void)mode; }
void dmm_set_mode(uint8_t mode) { (void)mode; }
void settings_note(const settings_state_t *settings) { (void)settings; }
void settings_flush(void) {}
uint8_t settings_load(settings_state_t *out) { memset(out, 0, sizeof(*out)); return 0; }
void board_buzzer_set_volume(uint8_t level) { (void)level; }
void board_backlight_set_level(uint8_t level) { (void)level; }
boot_export_result_t usb_msc_export_bootloader(const char *version, boot_export_progress_fn_t progress) {
    (void)version; (void)progress; return BOOT_EXPORT_OK;
}
void scope_hw_configure_channels(uint8_t tb, uint8_t r0, uint8_t r1, uint8_t dc0, uint8_t dc1, uint16_t dac0,
                                 uint16_t dac1) {
    (void)tb; (void)r0; (void)r1; (void)dc0; (void)dc1; (void)dac0; (void)dac1;
}
void scope_hw_arm(void) {}
void scope_hw_set_offsets(uint16_t a, uint16_t b) { (void)a; (void)b; }
uint8_t usb_msc_store_screenshot(void) { return 1; }
uint8_t usb_msc_saved_index(void) { return 1; }
uint8_t usb_msc_store_file(const char prefix[4], const char ext[3], uint32_t size, usb_msc_render_fn_t render) {
    (void)prefix; (void)ext; (void)size; (void)render; return 1;
}
void scope_hw_slow_start(uint8_t timebase) { (void)timebase; }
void scope_hw_slow_stop(void) {}
uint8_t scope_hw_enabled(void) { return 1; }
uint8_t scope_hw_ready(void) { return 1; }
uint8_t scope_hw_capture(uint8_t *dst, uint16_t len, uint8_t tb) { (void)dst; (void)len; (void)tb; return 0; }
uint8_t scope_hw_capture_point(uint8_t sample[2], uint8_t tb) { (void)sample; (void)tb; return 0; }
uint8_t scope_hw_slow_snapshot(uint8_t *a, uint8_t *b, uint16_t max, uint16_t *count, uint16_t *seq) {
    (void)a; (void)b; (void)max; (void)count; (void)seq; return 0;
}
uint8_t arb_file_count(void) { return 0; }
uint8_t arb_scan_files(void) { return 0; }
uint16_t arb_file_sample_count(uint8_t index) { (void)index; return 0; }
uint8_t arb_load_file(uint8_t index, uint8_t *buffer, uint16_t max) { (void)index; (void)buffer; (void)max; return 0; }
const char *arb_file_name(uint8_t index) { (void)index; return ""; }

// The multimeter reading shown in the scenes.
static const char *dmm_text = "12.345";
static const char *dmm_unit = "V";
static int32_t dmm_fixed = 123450;
static uint8_t dmm_short;
uint8_t dmm_has_reading(void) { return 1; }
uint8_t dmm_value_is_numeric(void) { return text_is_number(dmm_text); }
int32_t dmm_value_milli_units(void) { return dmm_fixed / 10; }
int32_t dmm_value_fixed_units(void) { return dmm_fixed; }
const char *dmm_value_text(void) { return dmm_text; }
const char *dmm_value_text_honest(void) { return dmm_text; }
uint8_t dmm_diode_continuity_active(void) { return dmm_short; }
const char *dmm_unit_text(void) { return dmm_unit; }
const char *dmm_status_text(void) { return ""; }
uint8_t dmm_reading_is_real(void) { return 1; }
uint32_t load_counter_read(void) { return 0; }
uint32_t load_counter_elapsed(uint32_t start, uint32_t end) { return end - start; }
void battery_update(void) {}
void battery_update_charging_status(void) {}
uint16_t battery_millivolts(void) { return 3950; }
uint8_t battery_percent(void) { return 80; }
uint8_t battery_is_charging(void) { return 0; }
void fw_update_status(fw_update_status_t *status) { memset(status, 0, sizeof(*status)); }

// ---- output -----------------------------------------------------------------
static const char *out_dir = "docs/img";

static void save(const char *name) {
    char path[256];
    const uint16_t *fb = lcd_framebuffer();
    snprintf(path, sizeof(path), "%s/%s.ppm", out_dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        exit(1);
    }
    fprintf(f, "P6\n%u %u\n255\n", LCD_WIDTH, LCD_HEIGHT);
    for (uint32_t i = 0; i < (uint32_t)LCD_WIDTH * LCD_HEIGHT; ++i) {
        uint16_t p = fb[i];
        unsigned char rgb[3] = {
            (unsigned char)(((p >> 11) & 0x1F) * 255 / 31),
            (unsigned char)(((p >> 5) & 0x3F) * 255 / 63),
            (unsigned char)((p & 0x1F) * 255 / 31),
        };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void fill_scope(double cycles, double amp1, double amp2) {
    for (unsigned i = 0; i < SCOPE_SAMPLE_COUNT; ++i) {
        double t = (double)i / SCOPE_SAMPLE_COUNT * cycles * 6.283185307;
        scope_samples[i * 2u] = (uint8_t)(128.0 + amp1 * sin(t));
        scope_samples[i * 2u + 1u] = (uint8_t)(128.0 + amp2 * (sin(t - 1.0) > 0 ? 1.0 : -1.0));
    }
    scope_frame_valid = 1;
    ++scope_frame_id;
}

static void lang(uint8_t l) {
    ui_settings.language = l;
    i18n_set_language(l);
}

static void scenes(const char *suffix) {
    char name[64];
#define SHOT(base) (snprintf(name, sizeof(name), "%s_%s", base, suffix), save(name))

    // multimeter
    ui_switch_mode(UI_MODE_DMM);
    ui.dmm_mode = DMM_MODE_DCV;
    ui.chrome_visible = 1;
    dmm_stats_reset();
    for (int i = 0; i < 5; ++i) {
        ui_dmm_measurement_updated();
    }
    ui_render();
    SHOT("dmm");
    (void)dmm_log_begin(1);
    ui.screenshot_overlay_ms = 0;
    ui_render();
    SHOT("dmm_rec");
    ui.screenshot_overlay_ms = SCREENSHOT_OVERLAY_MS;
    ui_render();
    SHOT("dmm_log_overlay");
    dmm_log_stop(&dmm_logger);
    ui.screenshot_overlay_ms = 0;

    // resistance: nearest standard values and colour code
    ui.dmm_mode = DMM_MODE_RES;
    dmm_text = "4.683";
    dmm_unit = "KOHM";
    dmm_fixed = 46830;
    dmm_stats_reset();
    ui_render();
    SHOT("dmm_eseries");
    // sorting: REL on a good part, 5 % tolerance, then a part 7 % high
    dmm_text = "4.700";
    dmm_fixed = 47000;
    dmm_toggle_relative();
    dmm_tol_set_step(4);
    dmm_text = "4.731";
    dmm_fixed = 47310;
    ui_dmm_measurement_updated();
    ui_render();
    SHOT("dmm_sort_pass");
    dmm_text = "5.029";
    dmm_fixed = 50290;
    ui_dmm_measurement_updated();
    ui_render();
    SHOT("dmm_sort_fail");
    dmm_toggle_relative();
    dmm_tol_set_step(0);
    // continuity catcher after two dropouts
    ui.dmm_mode = DMM_MODE_DIODE;
    dmm_apply_selected_mode();
    dmm_text = "0.012";
    dmm_unit = "KOHM";
    dmm_fixed = 120;
    for (int i = 0; i < 5; ++i) {
        dmm_short = (uint8_t)(i != 1 && i != 3);
        ui_dmm_measurement_updated();
    }
    ui_render();
    SHOT("dmm_breaks");
    dmm_short = 0;
    dmm_text = "12.345";
    dmm_unit = "V";
    dmm_fixed = 123450;
    ui.dmm_mode = DMM_MODE_DCV;

    // oscilloscope
    ui_switch_mode(UI_MODE_SCOPE);
    ui.running = 1;
    ui.chrome_visible = 0;   // the immersive scope view (how it runs)
    scope_ch_enabled[0] = scope_ch_enabled[1] = 1;
    scope_hide_traces = 0;
    ui.scope_timebase = 12;
    fill_scope(40.0, 60.0, 40.0);
    ui_render();
    SHOT("scope");
    ui.softkeys_ms = SOFTKEY_FLASH_MS;   // main parameter row, as after a key press
    ui_render();
    SHOT("scope_keys");
    ui.softkeys_ms = 0;
    ui_handle_keys(KEY_CH1);   // channel menu
    ui_render();
    SHOT("scope_ch_menu");
    scope_clear_menus();
    ui_handle_keys(KEY_F3);   // trigger menu
    ui_render();
    SHOT("scope_trig_menu");
    scope_clear_menus();
    ui_handle_keys(KEY_F4);   // measurement menu
    ui_render();
    SHOT("scope_meas_menu");
    scope_clear_menus();
    ui_handle_keys(KEY_F2);   // cursors
    ui_render();
    SHOT("scope_cursor_menu");
    scope_clear_menus();
    ui.scope_cursor_mode = 0;
    ui.chrome_visible = 0;
    ui_render();
    ui_handle_keys(KEY_CH1_LONG);   // MATH / Bode menu
    ui.chrome_visible = 0;
    ui_render();
    SHOT("scope_math_menu");
    ui_handle_keys(KEY_CH1_LONG);
    ui.chrome_visible = 0;

    // Bode plot with a first-order low-pass result
    scope_fft_src = SCOPE_FFT_BODE;
    ui_math_menu_visible = 0;
    bode_start_hz = 100;
    bode_stop_hz = 100000;
    bode_start_unit = 0;
    bode_stop_unit = 1;
    bode_steps = 40;
    for (uint8_t i = 0; i < bode_steps; ++i) {
        double f = (double)bode_step_freq_for(i, bode_steps);
        double r = f / 5000.0;
        bode_gain_db[i] = (float)(-10.0 * log10(1.0 + r * r));
        bode_phase_deg[i] = (float)(-atan(r) * 57.2957795);
    }
    bode_current_step = bode_steps;
    bode_is_sweeping = 0;
    ui.chrome_visible = 0;
    ui_render();
    SHOT("bode");
    ui_math_menu_visible = 1;
    scope_math_selected = 1;
    ui_render();
    SHOT("bode_menu");
    ui_math_menu_visible = 0;
    scope_fft_src = SCOPE_FFT_OFF;

    // baseline calibration dialog
    scope_auto_zero_active = 1;
    scope_auto_zero_mask = 3;
    scope_auto_zero_steps_left = 60;
    ui_render();
    SHOT("scope_cal");
    scope_auto_zero_active = 0;

    // generator, menu, settings
    ui_switch_mode(UI_MODE_GEN);
    ui.chrome_visible = 1;
    ui.gen_freq_hz = 1000;
    gen_freq_sync_editor_unit();
    ui_render();
    SHOT("gen");
    ui.overlay = UI_OVERLAY_MODE_MENU;
    ui.menu_index = 0;
    ui_render();
    SHOT("menu");
    ui.overlay = UI_OVERLAY_SETTINGS;
    ui.settings_row = 0;
    ui_render();
    SHOT("settings");
    ui.overlay = UI_OVERLAY_NONE;
#undef SHOT
}

int main(int argc, char **argv) {
    if (argc > 1) {
        out_dir = argv[1];
    }
    ui_init();
    // optional second argument: "en,uk" renders only those languages
    for (uint8_t l = 0; l < LANG_COUNT; ++l) {
        if (argc > 2 && !strstr(argv[2], i18n_language_code(l))) {
            continue;
        }
        lang(l);
        scenes(i18n_language_code(l));
    }
    printf("shots written to %s\n", out_dir);
    return 0;
}
