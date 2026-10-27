// View models for ui_screens.c, status bar, menus and overlays.
#include "ui_internal.h"
static battery_snapshot_t battery_snapshot;

static uint16_t mode_accent(void) {
    if (ui.mode == UI_MODE_SCOPE) {
        return C_SCOPE;
    }
    if (ui.mode == UI_MODE_GEN) {
        return C_GEN;
    }
    return C_DMM;
}

static const char *mode_title(void) {
    if (ui.mode == UI_MODE_SCOPE) {
        return "OSCILLOSCOPE";
    }
    if (ui.mode == UI_MODE_GEN) {
        return "SIGNAL GENERATOR";
    }
    return "MULTIMETER";
}

static void format_percent(char out[5]) {
    uint8_t pct = battery_percent();
    if (pct >= 100u) {
        out[0] = '1';
        out[1] = '0';
        out[2] = '0';
        out[3] = '%';
        out[4] = 0;
    } else if (pct >= 10u) {
        out[0] = (char)('0' + pct / 10u);
        out[1] = (char)('0' + pct % 10u);
        out[2] = '%';
        out[3] = 0;
    } else {
        out[0] = (char)('0' + pct);
        out[1] = '%';
        out[2] = 0;
    }
}

void format_u8_2(uint8_t value, char out[3]) {
    if (value > 99u) {
        value = 99u;
    }
    out[0] = (char)('0' + value / 10u);
    out[1] = (char)('0' + value % 10u);
    out[2] = 0;
}

void format_u16_3(uint16_t value, char out[4]) {
    if (value > 999u) {
        value = 999u;
    }
    out[0] = (char)('0' + value / 100u);
    out[1] = (char)('0' + (value / 10u) % 10u);
    out[2] = (char)('0' + value % 10u);
    out[3] = 0;
}

static void format_battery_voltage(char out[6]) {
    uint16_t mv = battery_millivolts();
    uint16_t whole = (uint16_t)(mv / 1000u);
    uint16_t frac = (uint16_t)((mv % 1000u + 5u) / 10u);
    if (frac >= 100u) {
        whole = (uint16_t)(whole + 1u);
        frac = 0;
    }

    out[0] = (char)('0' + whole);
    out[1] = '.';
    out[2] = (char)('0' + frac / 10u);
    out[3] = (char)('0' + frac % 10u);
    out[4] = 'V';
    out[5] = 0;
}

void format_gen_freq_digits(char out[5]) {
    uint16_t value = gen_freq_editor_value();

    out[0] = (char)('0' + (value / 1000u) % 10u);
    out[1] = (char)('0' + (value / 100u) % 10u);
    out[2] = (char)('0' + (value / 10u) % 10u);
    out[3] = (char)('0' + value % 10u);
    out[4] = 0;
}

static uint8_t battery_display_full(void) {
    return battery_percent() >= 100u;
}

static uint8_t battery_charge_indicator_visible(void) {
    return battery_is_charging();
}

static uint8_t battery_low_alert(void) {
    return ui.battery_low;
}

// Called after each battery measurement (every BATTERY_MEASURE_MS). The
// warning needs BATTERY_LOW_CONFIRM low readings in a row, so a load dip does
// not trigger it, and clears with charging or BATTERY_LOW_CLEAR_PCT.
void battery_low_update(void) {
    uint8_t pct = battery_percent();

    if (battery_is_charging() || pct >= BATTERY_LOW_CLEAR_PCT) {
        ui.battery_low = 0;
        ui.battery_low_count = 0;
        return;
    }
    if (pct > BATTERY_LOW_PCT) {
        ui.battery_low_count = 0;
        return;
    }
    if (!ui.battery_low && ++ui.battery_low_count >= BATTERY_LOW_CONFIRM) {
        ui.battery_low = 1;
        beep_preview_requested = 1;   // one short beep when the warning starts
    }
}

static uint16_t battery_alert_color(uint16_t normal) {
    if (!battery_low_alert()) {
        return normal;
    }
    return ui.battery_blink_on ? C_WARN : C_MUTED;
}

static uint16_t battery_voltage_bucket(void) {
    return (uint16_t)((battery_millivolts() + 25u) / 50u);
}

void battery_snapshot_store(void) {
    battery_snapshot.valid = 1;
    battery_snapshot.pct = battery_percent();
    battery_snapshot.charging = battery_is_charging();
    battery_snapshot.full = battery_display_full();
    battery_snapshot.voltage_bucket = battery_voltage_bucket();
}

uint8_t battery_snapshot_changed(void) {
    uint8_t pct = battery_percent();
    uint8_t charging = battery_is_charging();
    uint8_t full = battery_display_full();
    uint16_t voltage_bucket = battery_voltage_bucket();

    if (!battery_snapshot.valid ||
        pct != battery_snapshot.pct ||
        charging != battery_snapshot.charging ||
        full != battery_snapshot.full ||
        voltage_bucket != battery_snapshot.voltage_bucket) {
        battery_snapshot.valid = 1;
        battery_snapshot.pct = pct;
        battery_snapshot.charging = charging;
        battery_snapshot.full = full;
        battery_snapshot.voltage_bucket = voltage_bucket;
        return 1;
    }
    return 0;
}

static void draw_charge_bolt(uint16_t x, uint16_t y, uint16_t color) {
    static const uint8_t row_x[12] = {3, 3, 2, 2, 1, 1, 0, 3, 2, 2, 1, 0};
    static const uint8_t row_w[12] = {4, 4, 4, 4, 4, 7, 8, 5, 4, 4, 3, 2};

    for (uint8_t row = 0; row < 12u; ++row) {
        lcd_rect((uint16_t)(x + row_x[row]), (uint16_t)(y + row), row_w[row], 1, color);
    }
}

static void draw_battery(uint16_t x, uint16_t y, uint16_t bg) {
    uint8_t pct = battery_percent();
    uint8_t low = battery_low_alert();
    uint8_t alert_on = (uint8_t)(!low || ui.battery_blink_on);
    uint16_t fill = battery_display_full() ? 20u : (uint16_t)((uint32_t)pct * 20u / 100u);
    uint16_t frame_color = low ? (alert_on ? C_WARN : C_MUTED) : C_BATT;
    uint16_t fill_color = battery_display_full() ? C_BATT_FULL : (low ? C_WARN : C_BATT);

    lcd_rect(x, (uint16_t)(y - 5u), 40, 22, bg);
    lcd_frame(x, y, 24, 10, frame_color);
    lcd_rect((uint16_t)(x + 24), (uint16_t)(y + 3), 2, 4, frame_color);
    if (fill && alert_on) {
        lcd_rect((uint16_t)(x + 2), (uint16_t)(y + 2), fill, 6, fill_color);
    }
    if (battery_charge_indicator_visible()) {
        draw_charge_bolt((uint16_t)(x + 30u), y, C_BATT_FULL);
    }
}

static void draw_header_icon(uint16_t x, uint16_t y, const char *text, uint16_t color, uint16_t bg) {
    lcd_frame(x, y, 26, 10, color);
    lcd_text((uint16_t)(x + 4u), (uint16_t)(y + 1u), text, color, bg, 1);
}

static void draw_all_active_status_icons(uint16_t start_x, uint16_t y, uint16_t bg) {
    uint16_t current_x = start_x;

    uint8_t gen_active = (uint8_t)(gen_running || gen_output_applied);
    if (gen_active) {
        draw_header_icon(current_x, y, "GEN", C_GEN, bg);
        current_x -= 30u;
        
        if (gen_running && gen_sweep_mode != 0) {
            draw_header_icon(current_x, y, "SWP", C_GEN, bg);
            current_x -= 30u;
        }

        if (gen_running && gen_fm_mode != 0) {
            draw_header_icon(current_x, y, "FM ", C_GEN, bg);
            current_x -= 30u;
        }
    }

    if (scope_math_mode) {
        draw_header_icon(current_x, y, "MAT", C_GEN, bg); 
        current_x -= 30u;
    }

    if (scope_fft_is_spectrum()) {
        draw_header_icon(current_x, y, "FFT", C_GEN, bg);
        current_x -= 30u;
    } else if (scope_fft_src == SCOPE_FFT_XY) {
        draw_header_icon(current_x, y, "X-Y", C_GEN, bg);
        current_x -= 30u;
    } else if (scope_fft_src == SCOPE_FFT_BODE) {
        draw_header_icon(current_x, y, "BOD", C_GEN, bg);
        current_x -= 30u;
    }

    if (current_x >= 134u) {
        uint16_t clear_width = (uint16_t)(current_x - 134u + 26u);
        // battery text territory
        if (134u + clear_width > 250u) {
            clear_width = 250u - 134u;
        }
        lcd_rect(134, y, clear_width, 10, bg);
    }
}

void draw_battery_status_header(void) {
    char pct[5];
    char volts[6];

    format_percent(pct);
    format_battery_voltage(volts);

    // dynamic renderer starting at the safe rightmost coordinate (224)
    draw_all_active_status_icons(224, 7, C_TOP);
    
    lcd_rect(252, 4, 33, 21, C_TOP);
    lcd_text(254, 5, pct, battery_alert_color(C_TEXT), C_TOP, 1);
    lcd_text(254, 16, volts, battery_alert_color(C_MUTED), C_TOP, 1);
    draw_battery(280, 7, C_TOP);
}

void draw_battery_status_overlay(uint16_t bg) {
    char pct[5];

    format_percent(pct);

    draw_all_active_status_icons(224, 7, bg);
    
    lcd_rect(252, 5, 68, 15, bg);
    lcd_text(254, 9, pct, battery_alert_color(C_TEXT), bg, 1);
    draw_battery(280, 7, bg);
}

void draw_header(void) {
    uint16_t accent = mode_accent();
    lcd_rect(0, Y_HEADER, LCD_WIDTH, H_HEADER, C_TOP);
    lcd_rect(0, (uint16_t)(H_HEADER - 2), LCD_WIDTH, 2, accent);
    lcd_text(8, 6, mode_title(), C_TEXT, C_TOP, 2);

    draw_battery_status_header();
}

void draw_micro_status(uint16_t x, uint16_t y, uint16_t bg) {
    uint16_t accent = mode_accent();
    lcd_rect(x, y, 118, 13, bg);
    lcd_rect(x, y, 3, 13, accent);
    lcd_text((uint16_t)(x + 7), (uint16_t)(y + 4), mode_title(), C_TEXT, bg, 1);
}

// ===========================================================================
// Redesigned screens (ui_screens.c): view builders + thin wrappers that keep
// the historical draw_* names used by the key handlers and render jobs.
// ===========================================================================

scr_status_t ui_build_status(void) {
    scr_status_t s;
    s.mode = ui.mode == UI_MODE_SCOPE ? SCR_MODE_SCOPE : (ui.mode == UI_MODE_GEN ? SCR_MODE_GEN : SCR_MODE_DMM);
    s.battery_pct = battery_percent();
    s.charging = battery_is_charging();
    s.battery_low = battery_low_alert();
    s.blink_on = ui.battery_blink_on;
    s.gen_active = (uint8_t)(gen_running || gen_output_applied);
    s.sweep_active = (uint8_t)(gen_running && gen_sweep_mode != 0u);
    s.fm_active = (uint8_t)(gen_running && gen_fm_mode != 0u);
    s.math_active = scope_math_mode ? 1u : 0u;
    s.fft_kind = scope_fft_is_spectrum() ? 1u
                 : (scope_fft_src == SCOPE_FFT_XY ? 2u : (scope_fft_src == SCOPE_FFT_BODE ? 3u : 0u));
    s.rec_active = dmm_log_active();
    return s;
}

void draw_dmm_panel(void) {
    scr_dmm_view_t v;
    dmm_build_view(&v);
    scr_dmm_panel(&v);
}

void draw_dmm_softkeys(void) {
    scr_dmm_view_t v;
    dmm_build_view(&v);
    scr_dmm_softkeys(&v);
}

void draw_dmm_screen(void) {
    scr_dmm_view_t v;
    dmm_build_view(&v);
    scr_dmm(&v);
}

void format_4_digits(uint32_t value, char out[5]) {
    if (value > 9999u) {
        value = 9999u;
    }
    out[0] = (char)('0' + (value / 1000u) % 10u);
    out[1] = (char)('0' + (value / 100u) % 10u);
    out[2] = (char)('0' + (value / 10u) % 10u);
    out[3] = (char)('0' + value % 10u);
    out[4] = 0;
}

void draw_gen_param_row(uint16_t x, uint16_t y) {
    scr_gen_view_t v;
    (void)x;
    (void)y;
    gen_build_view(&v);
    scr_gen_params(&v);
}

void draw_generator(void) {
    scr_gen_view_t v;
    gen_build_view(&v);
    scr_gen(&v);
}

void draw_gen_preview_and_params(void) {
    scr_gen_view_t v;
    gen_build_view(&v);
    scr_gen_preview(&v);
    scr_gen_params(&v);
    scr_gen_sweep_menu(&v);
}

void draw_mode_menu(void) {
    scr_menu_view_t v;
    v.status = ui_build_status();
    v.selected = ui.menu_index < 4u ? ui.menu_index : 0u;
    scr_menu(&v);
}

void draw_settings_menu(void) {
    scr_settings_view_t v;
    v.status = ui_build_status();
    v.selected = ui.settings_row < SETTINGS_SELECTABLE_COUNT ? ui.settings_row : 0u;
    v.beep_level = ui_settings.beep_level;
    v.brightness_level = ui_settings.brightness_level;
    v.startup_screen = ui_settings.startup_screen;
    v.sleep_mode = ui_settings.sleep_enabled;
    v.language = ui_settings.language;
    v.version = FIRMWARE_VERSION_TEXT;
    v.hw_target = HW_TARGET_NAME;
    scr_settings(&v);
}

void draw_boot_export_overlay(void) {
    scr_boot_export_view_t v;
    if (ui.overlay != UI_OVERLAY_SETTINGS || ui.boot_export_state == BOOT_EXPORT_UI_NONE) {
        return;
    }
    v.state = ui.boot_export_state;
    v.result = ui.boot_export_result;
    v.percent = ui.boot_export_percent;
    v.file_name = BOOTLOADER_FILE_NAME;
    scr_boot_export_overlay(&v);
}

void draw_fw_update_overlay(uint16_t bg) {
    fw_update_status_t status;
    scr_fw_view_t v;

    (void)bg;
    fw_update_status(&status);
    if (status.state == FW_UPDATE_STATE_IDLE) {
        return;
    }
    v.state = status.state;
    v.error = status.error;
    v.kbytes = status.bytes / 1024u;
    scr_fw_overlay(&v);
}

void draw_screenshot_overlay(uint16_t bg) {
    (void)bg;
    if (!ui.screenshot_overlay_ms) {
        return;
    }
    scr_screenshot_overlay(ui.screenshot_state == SCREENSHOT_STATE_SAVING ? 0u
                           : (ui.screenshot_state == SCREENSHOT_STATE_OK ? 1u
                              : (ui.screenshot_state == SCREENSHOT_STATE_RECORDING ? 3u : 2u)),
                           ui.screenshot_title);
}

void draw_softkeys(void) {
    if (ui.mode == UI_MODE_DMM) {
        draw_dmm_softkeys();
        return;
    }
    if (ui.mode == UI_MODE_GEN) {
        draw_gen_param_row(0, 0);
        return;
    }
    lcd_rect(0, Y_SOFT, LCD_WIDTH, H_SOFT, C_BG);
    if (ui.scope_move_mode) {
        draw_scope_move_param_row(UI_PARAM_ROW_X, (uint16_t)(Y_SOFT + 4u));
    } else if (ui.scope_cursor_menu) {
        draw_scope_cursor_param_row(UI_PARAM_ROW_X, (uint16_t)(Y_SOFT + 4u));
    } else if (ui.scope_channel_menu) {
        draw_scope_channel_param_row(UI_PARAM_ROW_X, (uint16_t)(Y_SOFT + 4u));
    } else if (ui.scope_trigger_menu) {
        draw_scope_trigger_param_row(UI_PARAM_ROW_X, (uint16_t)(Y_SOFT + 4u));
    } else if (ui.scope_measure_menu) {
        draw_scope_measure_param_row(UI_PARAM_ROW_X, (uint16_t)(Y_SOFT + 4u));
    } else {
        draw_scope_param_row(UI_PARAM_ROW_X, (uint16_t)(Y_SOFT + 4u));
    }
}

uint8_t battery_blink_tick(uint32_t elapsed_ms) {
    if (!battery_low_alert()) {
        ui.battery_blink_ms = 0;
        if (!ui.battery_blink_on) {
            ui.battery_blink_on = 1;
            return 1;
        }
        return 0;
    }

    uint32_t next = (uint32_t)ui.battery_blink_ms + elapsed_ms;
    if (next >= BATTERY_LOW_BLINK_MS) {
        ui.battery_blink_ms = 0;
        ui.battery_blink_on ^= 1u;
        return 1;
    }

    ui.battery_blink_ms = (uint16_t)next;
    return 0;
}

void softkeys_flash_for(uint16_t ms) {
    if (!ui.chrome_visible) {
        ui.softkeys_ms = ms;
    }
}

void softkeys_flash(void) {
    softkeys_flash_for(SOFTKEY_FLASH_MS);
}
