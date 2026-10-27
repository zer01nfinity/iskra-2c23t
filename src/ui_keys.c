// Key handling: global keys, menus, settings and per-screen dispatch.
#include "ui_internal.h"

// Per-screen key handlers (strategy table). The global keys (long presses,
// MENU, menus and overlays) are handled in ui_handle_keys before these.
typedef struct {
    void (*softkey)(uint8_t index);          // F1..F4 as 0..3
    void (*ok)(void);
    void (*auto_key)(void);
    void (*save)(void);
    void (*channel)(uint8_t ch);             // CH1 / CH2
    void (*adjust)(int8_t dir, uint8_t repeat);   // arrows on the selected value
} ui_screen_keys_t;

static const ui_screen_keys_t screen_keys[UI_MODE_COUNT] = {
    [UI_MODE_DMM] = {dmm_on_softkey, dmm_on_ok, dmm_on_auto, dmm_on_save, dmm_on_channel, dmm_on_adjust},
    [UI_MODE_SCOPE] = {scope_on_softkey, scope_on_ok, scope_on_auto, scope_on_save, scope_on_channel, scope_on_adjust},
    [UI_MODE_GEN] = {gen_on_softkey, gen_on_ok, gen_on_auto, gen_on_save, gen_on_channel, gen_on_adjust},
};

static const ui_screen_keys_t *screen(void) {
    return &screen_keys[ui.mode < UI_MODE_COUNT ? ui.mode : UI_MODE_DMM];
}

static void settings_cycle_startup(int8_t dir) {
    uint8_t value = ui_settings.startup_screen;

    if (value >= SETTINGS_START_COUNT) {
        value = SETTINGS_START_DMM;
    } else if (dir > 0) {
        value = value == SETTINGS_START_GEN ? SETTINGS_START_MENU : (uint8_t)(value + 1u);
    } else {
        value = value == SETTINGS_START_MENU ? SETTINGS_START_GEN : (uint8_t)(value - 1u);
    }

    ui_settings.startup_screen = value;
}

static void boot_export_progress(uint8_t percent) {
    if (percent < 100u && percent < ui.boot_export_percent + 5u) {
        return;
    }
    ui.boot_export_percent = percent;
    ui_render();
}

static void settings_adjust_current(int8_t dir) {
    uint8_t changed = 1;

    if (ui.settings_row == 0u) {
        cycle_u8(&ui_settings.beep_level, SETTINGS_LEVEL_COUNT, dir);
        board_buzzer_set_volume(beep_level_percent[ui_settings.beep_level]);
        if (ui_settings.beep_level) {
            beep_preview_requested = 1;
        }
    } else if (ui.settings_row == 1u) {
        cycle_u8(&ui_settings.brightness_level, SETTINGS_LEVEL_COUNT, dir);
        board_backlight_set_level(brightness_level_percent[ui_settings.brightness_level]);
    } else if (ui.settings_row == 2u) {
        settings_cycle_startup(dir);
    } else if (ui.settings_row == 3u) {
        cycle_u8(&ui_settings.sleep_enabled, SETTINGS_SLEEP_COUNT, dir);
        ui.sleep_ms = 0;
        ui.sleep_due = 0;
    } else if (ui.settings_row == SETTINGS_LANGUAGE_ROW) {
        cycle_u8(&ui_settings.language, SETTINGS_LANGUAGE_COUNT, dir);
        i18n_set_language(ui_settings.language);
    } else {
        (void)dir;
        changed = 0;
    }
    if (changed) {
        settings_note(&ui_settings);
    }
}

static void ui_handle_horizontal_key(int8_t dir) {
    if (ui.mode == UI_MODE_DMM) {
        if (!dmm_tol_adjust(dir)) {   // with REL on the arrows set the sorting tolerance
            dmm_step_all_modes(dir);
        }
        ui_render_local_change();
    } else if (ui.mode == UI_MODE_SCOPE) {
        if (ui.scope_move_mode) {
            scope_adjust_h_pos(dir);
        } else if (ui.scope_cursor_menu) {
            softkeys_flash();
            scope_step_cursor_menu(dir);
        } else if (ui.scope_measure_menu) {
            softkeys_flash();
            scope_step_measure_menu(dir);
        } else if (ui.scope_channel_menu || ui.scope_trigger_menu) {
            softkeys_flash();
            scope_step_param(dir);
        } else {
            scope_step_timebase(dir);
        }
        ui_render_mode_content();
    } else if (ui.mode == UI_MODE_GEN) {
        gen_advance_editor_or_param(dir);
        ui_render_gen_params();
    }
}

static void ui_handle_vertical_key(int8_t screen_dir, uint8_t repeat) {
    if (ui.mode == UI_MODE_GEN) {
        ui_render_gen_adjust_result(gen_adjust_current_value(screen_dir, repeat));
        return;
    }

    if (ui.mode == UI_MODE_SCOPE && scope_softkey_menu_open()) {
        softkeys_flash();
    }
    if (ui.mode == UI_MODE_SCOPE && ui.scope_move_mode) {
        scope_adjust_active_channel_pos(screen_dir);
    } else if (ui.mode == UI_MODE_SCOPE && ui.scope_cursor_menu) {
        scope_adjust_cursor_menu_value(screen_dir, repeat);
    } else if (ui.mode == UI_MODE_SCOPE && ui.scope_measure_menu) {
        scope_adjust_measure_menu_item(screen_dir);
    } else if (ui.mode == UI_MODE_SCOPE && ui.scope_channel_menu && ui.scope_param == SCOPE_PARAM_GAIN) {
        scope_cycle_active_channel_vdiv(screen_dir);
    } else if (ui.mode == UI_MODE_SCOPE &&
               ui.scope_trigger_menu &&
               ui.scope_param == SCOPE_PARAM_TRIG_LEVEL) {
        scope_adjust_trigger_level_key((int8_t)-screen_dir, repeat);
    } else {
        screen()->adjust((int8_t)-screen_dir, repeat);
    }
    ui_render_local_change();
}

static void ui_open_mode_menu_item(uint8_t index) {
    ui.boot_export_state = BOOT_EXPORT_UI_NONE;
    ui.boot_export_overlay_ms = 0;
    if (index > 3u) {
        index = 0;
    }
    ui.menu_index = index;
    if (index < 3u) {
        ui_switch_mode((ui_mode_t)index);
    } else {
        ui.overlay = UI_OVERLAY_SETTINGS;
        ui.settings_row = 0;
    }
}

static void ui_direct_mode(uint8_t index) {
    scope_clear_menus();
    ui.scope_move_menu_ms = 0;
    ui.scope_move_sel = SCOPE_MOVE_SEL_CHANNEL;
    dmm_pause_for_menu_overlay();
    ui.overlay = UI_OVERLAY_NONE;
    ui.chrome_visible = 0;
    ui_open_mode_menu_item(index);
}

static void ui_handle_menu_keys(uint32_t events) {
    if (ui.overlay == UI_OVERLAY_MODE_MENU) {
        if (events & KEY_MENU) {
            cycle_u8(&ui.menu_index, 4, 1);
            ui_render();
            return;
        }
        if (events & KEY_MOVE) {
            ui_open_mode_menu_item(0);
            ui_render();
            return;
        }
        if (events & KEY_F2) {
            ui_open_mode_menu_item(1);
            ui_render();
            return;
        }
        if (events & KEY_F3) {
            ui_open_mode_menu_item(2);
            ui_render();
            return;
        }
        if (events & KEY_F4) {
            ui_open_mode_menu_item(3);
            ui_render();
            return;
        }
        if (events & KEY_OK) {
            ui_open_mode_menu_item(ui.menu_index);
            ui_render();
            return;
        }
        if (events & KEY_RIGHT) {
            cycle_u8(&ui.menu_index, 4, 1);
            ui_render();
            return;
        }
        if (events & KEY_LEFT) {
            cycle_u8(&ui.menu_index, 4, -1);
            ui_render();
            return;
        }
        return;
    }

    if (ui.boot_export_state == BOOT_EXPORT_UI_CONFIRM) {
        if (events & KEY_REPEAT) {
            return;
        }
        if (events & KEY_MENU) {
            ui.boot_export_state = BOOT_EXPORT_UI_NONE;
        } else if (events & KEY_OK) {
            ui.boot_export_state = BOOT_EXPORT_UI_SAVING;
            ui.boot_export_percent = 0;
            ui_render();
            ui.boot_export_result = usb_msc_export_bootloader(FIRMWARE_VERSION_TEXT, boot_export_progress);
            ui.boot_export_state = BOOT_EXPORT_UI_RESULT;
            ui.boot_export_overlay_ms = 6000;
        }
        ui_render();
        return;
    }
    ui.boot_export_state = BOOT_EXPORT_UI_NONE;
    ui.boot_export_overlay_ms = 0;

    if (events & KEY_MENU) {
        dmm_pause_for_menu_overlay();
        ui.overlay = UI_OVERLAY_MODE_MENU;
        ui.menu_index = 3;
        ui_render();
        return;
    }

    // KEY_UP is wired to the physically lower arrow (see board.c and the sweep /
    // math menus), so it moves the selection down the list.
    if (events & KEY_UP) {
        cycle_u8(&ui.settings_row, SETTINGS_SELECTABLE_COUNT, 1);
        ui_render();
        return;
    }
    if (events & KEY_DOWN) {
        cycle_u8(&ui.settings_row, SETTINGS_SELECTABLE_COUNT, -1);
        ui_render();
        return;
    }
    if (events & (KEY_RIGHT | KEY_LEFT)) {
        if (ui.settings_row != SETTINGS_BOOT_EXPORT_ROW) {
            settings_adjust_current((events & KEY_RIGHT) ? 1 : -1);
        }
        ui_render();
        return;
    }
    if (events & (KEY_OK | KEY_AUTO)) {
        if (ui.settings_row == SETTINGS_BOOT_EXPORT_ROW) {
            if (events & KEY_OK) {
                ui.boot_export_state = BOOT_EXPORT_UI_CONFIRM;
            }
        } else {
            settings_adjust_current(1);
        }
        ui_render();
        return;
    }
}

void ui_handle_keys(uint32_t events) {
    ui.idle_ms = 0;
    ui.sleep_ms = 0;
    ui.sleep_due = 0;

    if (events == 0) return;

    if (ui.overlay == UI_OVERLAY_SETTINGS && ui.boot_export_state == BOOT_EXPORT_UI_CONFIRM) {
        ui_handle_menu_keys(events);
        return;
    }

    // Long F1..F4 switch the function from anywhere, also out of these menus.
    if (events & (KEY_MOVE_LONG | KEY_F2_LONG | KEY_F3_LONG | KEY_F4_LONG)) {
        if (ui_math_menu_visible) {
            math_menu_close();
        }
        if (gen_sweep_menu_active) {
            gen_sweep_menu_close();
        }
    }
    if (gen_sweep_menu_active && ui_handle_keys_gen_sweep_menu(events)) {
        return;
    }
    if (ui_math_menu_visible && ui_handle_keys_math_menu(events)) {
        return;
    }

    if (ui_math_menu_visible && (ui.mode != UI_MODE_SCOPE || ui.overlay != UI_OVERLAY_NONE)) {
        ui_math_menu_visible = 0;
    }

    if ((events & KEY_CH1_LONG) &&
        ui.mode == UI_MODE_SCOPE &&
        ui.overlay == UI_OVERLAY_NONE &&
        (!scope_any_menu_open() || ui_math_menu_visible)) {
        ui_math_menu_visible = !ui_math_menu_visible;
        if (ui_math_menu_visible) {
            scope_math_mode = ui_settings.scope_math_mode;
            scope_math_op = ui_settings.scope_math_op;
            scope_fft_src = ui_settings.scope_fft_src;
            scope_fft_src_menu_saved = scope_fft_src;
            scope_math_selected = ui_settings.scope_math_selected;
            scope_fft_window = ui_settings.scope_fft_window;
            scope_fft_display = ui_settings.scope_fft_display;
            scope_hide_traces = ui_settings.scope_hide_traces;
            bode_start_hz = ui_settings.bode_start_hz;
            bode_stop_hz = ui_settings.bode_stop_hz;
            bode_steps = bode_clamp_steps(ui_settings.bode_steps);
            if (scope_fft_src == SCOPE_FFT_XY) {
                ui.scope_display = SCOPE_DISPLAY_XY; 
            } else {
                ui.scope_display = SCOPE_DISPLAY_YT;
            }
        }
        ui_render_local_change();
        return; 
    }

    if (gen_sweep_menu_active && (ui.mode != UI_MODE_GEN || ui.overlay != UI_OVERLAY_NONE)) {
        gen_sweep_menu_close();
    }

    if ((events & KEY_CH1_LONG) && ui.mode == UI_MODE_DMM && ui.overlay == UI_OVERLAY_NONE) {
        dmm_log_toggle();
        return;
    }

    if ((events & KEY_CH1_LONG) && ui.mode == UI_MODE_GEN && !gen_sweep_menu_active) {
        gen_sweep_menu_active = 1;
        gen_sweep_row_selected = SWEEP_ROW_MODE;
        ui_edit_digit_active = 0;
        ui_edit_digit_index = 0;

        ui_render_local_change();
        return;
    }

    if (events & KEY_SAVE_LONG) {
        capture_screenshot_now();
        return;
    }

    if (events & KEY_MOVE_LONG) {
        ui_direct_mode(0);
        ui_render();
        return;
    }
    if (events & KEY_F2_LONG) {
        ui_direct_mode(1);
        ui_render();
        return;
    }
    if (events & KEY_F3_LONG) {
        ui_direct_mode(2);
        ui_render();
        return;
    }
    if (events & KEY_F4_LONG) {
        ui_direct_mode(3);
        ui_render();
        return;
    }

    if (ui.overlay != UI_OVERLAY_NONE) {
        ui_handle_menu_keys(events);
        return;
    }

    if ((events & KEY_AUTO_LONG) && ui.mode == UI_MODE_SCOPE) {
        scope_auto_zero_begin(scope_auto_zero_long_mask());
        ui_render();
        return;
    }

    if (scope_auto_zero_active && ui.mode == UI_MODE_SCOPE) {
        return;
    }

    if (ui.mode == UI_MODE_SCOPE && scope_any_menu_open()) {
        scope_transient_menu_touch();
    }

    if ((events & KEY_MENU) && ui.mode == UI_MODE_SCOPE && scope_close_open_menu()) {
        ui_render();
        return;
    }
    if (events & KEY_MENU) {
        scope_clear_menus();
        ui.scope_move_menu_ms = 0;
        ui.scope_move_sel = SCOPE_MOVE_SEL_CHANNEL;
        dmm_pause_for_menu_overlay();
        ui.overlay = UI_OVERLAY_MODE_MENU;
        ui.menu_index = (uint8_t)ui.mode;
        if (ui.menu_index >= 4u) {
            ui.menu_index = 0;
        }
        ui.chrome_visible = 1;
        ui_render();
        return;
    }

    if (events & KEY_RIGHT) {
        ui_handle_horizontal_key(1);
        return;
    }
    if (events & KEY_LEFT) {
        ui_handle_horizontal_key(-1);
        return;
    }
    {
        static const uint32_t softkeys[4] = {KEY_MOVE, KEY_F2, KEY_F3, KEY_F4};
        for (uint8_t i = 0; i < 4u; ++i) {
            if (events & softkeys[i]) {
                softkeys_flash();
                screen()->softkey(i);
                return;
            }
        }
    }
    if (events & KEY_AUTO) {
        screen()->auto_key();
        return;
    }
    if (events & KEY_OK) {
        screen()->ok();
        return;
    }
    if (events & KEY_UP) {
        ui_handle_vertical_key(-1, (events & KEY_REPEAT) ? 1u : 0u);
        return;
    }
    if (events & KEY_DOWN) {
        ui_handle_vertical_key(1, (events & KEY_REPEAT) ? 1u : 0u);
        return;
    }
    if (events & (KEY_CH1 | KEY_CH2)) {
        screen()->channel((events & KEY_CH1) ? 1u : 2u);
        return;
    }
    if (events & KEY_SAVE) {
        screen()->save();
    }
}
