// UI core: state, init, mode switching, the periodic tick and render dispatch.
#include "ui_internal.h"

ui_state_t ui = {
    .mode = UI_MODE_DMM,
    .overlay = UI_OVERLAY_NONE,
    .running = 1,
    .auto_range = 1,
    .chrome_visible = 1,
    .active_ch = 1,
    .gen_param = GEN_DEFAULT_PARAM,
    .gen_duty_percent = GEN_DEFAULT_DUTY_PERCENT,
    .gen_amp_tenths_v = GEN_DEFAULT_AMP_TENTHS,
    .gen_freq_hz = GEN_DEFAULT_FREQ_HZ,
    .battery_blink_on = 1,
};

uint8_t ui_load_pct;
uint8_t ui_load_peak_pct;
uint16_t ui_render_ms_x10;
static uint32_t ui_last_render_ticks;
static uint32_t ui_fw_update_sequence;
uint8_t beep_preview_requested;
uint8_t ui_edit_digit_index = 0; // 0 to 3 (which of the 4 digits is active)
uint8_t ui_edit_digit_active = 0; // 1 if we clicked into a digit editor field 
settings_state_t ui_settings;

void ui_text_copy(char *dst, const char *src, uint8_t max_len) {
    uint8_t i = 0;

    if (!max_len) {
        return;
    }
    while (i < (uint8_t)(max_len - 1u) && src[i]) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = 0;
}

void ui_text_append(char *dst, const char *src, uint8_t max_len) {
    uint8_t pos = 0;

    if (!max_len) {
        return;
    }
    while (pos < (uint8_t)(max_len - 1u) && dst[pos]) {
        ++pos;
    }
    while (pos < (uint8_t)(max_len - 1u) && *src) {
        dst[pos++] = *src++;
    }
    dst[pos] = 0;
}

uint8_t ui_text_equal(const char *a, const char *b) {
    while (*a && *b) {
        if (*a++ != *b++) {
            return 0;
        }
    }
    return *a == *b;
}

static ui_render_job_t current_render_job;

static void ui_draw_full_scene(void) {
    if (ui.mode == UI_MODE_DMM) {
        draw_dmm_screen();
        return;
    }
    if (ui.mode == UI_MODE_GEN) {
        draw_generator();
        return;
    }
    if (!ui.chrome_visible) {
        draw_scope_immersive();
        return;
    }
    draw_header();
    draw_scope();
    draw_softkeys();
}

void ui_draw_mode_content_scene(void) {
    ui_draw_full_scene();
}

static void ui_draw_local_change_scene(void) {
    if (ui.mode != UI_MODE_DMM) {
        ui_draw_mode_content_scene();
        return;
    }
    draw_dmm_panel();
    draw_dmm_softkeys();
}

static void ui_draw_dmm_reading_scene(void) {
    if (ui.mode != UI_MODE_DMM) {
        ui_draw_mode_content_scene();
        return;
    }
    draw_dmm_panel();
}

static void ui_draw_battery_status_scene(void) {
    if (ui.mode == UI_MODE_SCOPE) {
        if (ui.chrome_visible) {
            draw_battery_status_header();
        } else {
            draw_battery_status_overlay(RGB565(4, 8, 11));
        }
        return;
    }
    {
        scr_status_t s = ui_build_status();
        uint16_t accent = ui.mode == UI_MODE_GEN ? TH_ACCENT_GEN : TH_ACCENT_DMM;
        const char *title = ui.mode == UI_MODE_GEN ? tr(STR_SIGNAL_GENERATOR) : tr(STR_MULTIMETER);
        if (ui.chrome_visible) {
            scr_header_status_only(&s);
        } else {
            scr_micro_status(&s, title, accent);
        }
    }
}

static void ui_draw_gen_params_scene(void) {
    if (ui.mode != UI_MODE_GEN) {
        ui_draw_local_change_scene();
        return;
    }
    draw_gen_param_row(0, 0);
}

static void ui_draw_gen_preview_params_scene(void) {
    if (ui.mode != UI_MODE_GEN) {
        ui_draw_local_change_scene();
        return;
    }
    draw_gen_preview_and_params();
}

static void ui_render_dispatch(void *ctx) {
    (void)ctx;
    if (ui.overlay == UI_OVERLAY_MODE_MENU) {
        draw_mode_menu();
        draw_fw_update_overlay(C_BG);
        draw_screenshot_overlay(C_BG);
        return;
    }
    if (ui.overlay == UI_OVERLAY_SETTINGS) {
        draw_settings_menu();
        draw_fw_update_overlay(C_BG);
        draw_screenshot_overlay(C_BG);
        draw_boot_export_overlay();
        return;
    }
    if (current_render_job == UI_RENDER_MODE_CONTENT) {
        ui_draw_mode_content_scene();
    } else if (current_render_job == UI_RENDER_LOCAL_CHANGE) {
        ui_draw_local_change_scene();
    } else if (current_render_job == UI_RENDER_DMM_READING) {
        ui_draw_dmm_reading_scene();
    } else if (current_render_job == UI_RENDER_BATTERY) {
        ui_draw_battery_status_scene();
    } else if (current_render_job == UI_RENDER_SCOPE_FRAME) {
        ui_draw_scope_frame_scene();
    } else if (current_render_job == UI_RENDER_GEN_PARAMS) {
        ui_draw_gen_params_scene();
    } else if (current_render_job == UI_RENDER_GEN_PREVIEW_PARAMS) {
        ui_draw_gen_preview_params_scene();
    } else {
        ui_draw_full_scene();
    }
    draw_scope_calibration_overlay();
    if (!ui.chrome_visible && (ui.softkeys_ms || scope_any_menu_open())) {
        draw_softkeys();
    }
    draw_fw_update_overlay((!ui.chrome_visible && ui.mode == UI_MODE_SCOPE) ? RGB565(4, 8, 11) : C_BG);
    draw_screenshot_overlay((!ui.chrome_visible && ui.mode == UI_MODE_SCOPE) ? RGB565(4, 8, 11) : C_BG);
}

static void ui_render_job(ui_render_job_t job) {
    uint32_t start = load_counter_read();
    current_render_job = job;
    lcd_render(ui_render_dispatch, 0);
    ui_last_render_ticks = load_counter_elapsed(start, load_counter_read());
    if (job == UI_RENDER_FULL || job == UI_RENDER_BATTERY ||
        (!ui.chrome_visible && (job == UI_RENDER_MODE_CONTENT || job == UI_RENDER_SCOPE_FRAME))) {
        battery_snapshot_store();
    }
}

void ui_render(void) {
    ui_render_job(UI_RENDER_FULL);
}

void ui_render_mode_content(void) {
    ui_render_job(UI_RENDER_MODE_CONTENT);
}

void ui_render_local_change(void) {
    ui_render_job(UI_RENDER_LOCAL_CHANGE);
}

static void ui_render_dmm_reading(void) {
    ui_render_job(UI_RENDER_DMM_READING);
}

void ui_redraw_battery_status(void) {
    ui_render_job(UI_RENDER_BATTERY);
}

void ui_render_scope_frame(void) {
    ui_render_job(UI_RENDER_SCOPE_FRAME);
}

void ui_render_gen_params(void) {
    ui_render_job(UI_RENDER_GEN_PARAMS);
}

static void ui_render_gen_preview_params(void) {
    ui_render_job(UI_RENDER_GEN_PREVIEW_PARAMS);
}

void ui_switch_mode(ui_mode_t mode) {
    ui_mode_t old_mode = ui.mode;

    if (ui.mode != mode) {
        dmm_stats_reset();
    }
    if (old_mode == UI_MODE_GEN && mode != UI_MODE_GEN) {
        gen_running = ui.running ? 1u : 0u;
        if (gen_running || gen_output_applied || gen_deferred_apply) {
            gen_apply();
        } else {
            gen_deferred_apply = 0;
            gen_deferred_apply_ms = 0;
        }
    }
    if (old_mode == UI_MODE_SCOPE && mode != UI_MODE_SCOPE) {
        scope_hw_slow_stop();
        if (scope_fft_src == 4u) {
            bode_shutdown(0);
        }
    }
    if (mode != UI_MODE_DMM) {
        dmm_live_wire_alert = 0;
        dmm_pause();
        dmm_hw4_set_mode_gate(0);
    }
    ui.mode = mode;
    ui.overlay = UI_OVERLAY_NONE;
    ui.chrome_visible = 0;
    ui.idle_ms = 0;
    ui.softkeys_ms = 0;
    ui.scope_move_menu_ms = 0;
    scope_clear_menus();
    ui.scope_measure_menu_sel = SCOPE_MEASURE_MENU_VALUE;
    ui.scope_cursor_menu_sel = SCOPE_CURSOR_MENU_MODE;
    if (mode == UI_MODE_SCOPE) {
        ui.scope_param = SCOPE_PARAM_POSITION;
        scope_auto_channel_mask = 0;
        scope_auto_channel_steps_left = 0;
        scope_auto_channel_second_pass = 0;
        scope_sanitize_state();
        ui.running = 1;
        ui.scope_ms = 0;
        scope_frame_valid = 0;
        scope_auto_time_active = 0;
        scope_auto_time_mask = 0;
        scope_auto_time_steps_left = 0;
        scope_apply_settings();
        if (scope_fft_src == 4u) {
            bode_begin_sweep();
        }
    } else if (mode == UI_MODE_GEN) {
        ui.running = gen_running;
        gen_freq_edit_pos = 0;
        gen_freq_sync_editor_unit();
        gen_prepare_state();
        gen_deferred_apply = 0;
        gen_deferred_apply_ms = 0;
    } else {
        // Return to the last chosen function instead of reverting to AUTO.
        // Current ranges are never restored: a probe left in a current jack
        // must not be presented as a voltage measurement (and vice versa).
        uint8_t restored = dmm_sanitize_mode(ui_settings.dmm_mode);
        if (restored >= DMM_MODE_AC_HI_CURR) {
            restored = DMM_MODE_AUTO;
        }
        ui.dmm_mode = restored;
        ui.auto_range = restored == DMM_MODE_AUTO ? 1u : 0u;
        dmm_hold_active = 0;
        dmm_rel_active = 0;
        dmm_range_unlock();
        dmm_stats_reset();
        if (old_mode == UI_MODE_DMM) {
            dmm_set_mode(restored);
        } else {
            gen_stop();
            dmm_reenter(restored);
        }
        ui_settings.dmm_mode = restored;
    }
    ui_settings.last_screen = (uint8_t)mode;
    settings_note(&ui_settings);
}

void ui_init(void) {
    settings_state_t saved;
    ui_mode_t start_mode = UI_MODE_DMM;
    uint8_t start_in_menu;

    battery_update();
    (void)settings_load(&saved);
    ui_settings_copy(&ui_settings, &saved);
    i18n_set_language(ui_settings.language);

    start_in_menu = ui_settings.startup_screen == SETTINGS_START_MENU ? 1u : 0u;

    if (ui_settings.startup_screen == SETTINGS_START_SCOPE) {
        start_mode = UI_MODE_SCOPE;
    } else if (ui_settings.startup_screen == SETTINGS_START_GEN) {
        start_mode = UI_MODE_GEN;
    }

    ui.gen_duty_percent = GEN_DEFAULT_DUTY_PERCENT;
    ui.gen_amp_tenths_v = GEN_DEFAULT_AMP_TENTHS;
    ui.gen_freq_hz = GEN_DEFAULT_FREQ_HZ;
    gen_freq_unit = GEN_DEFAULT_FREQ_UNIT;
    gen_freq_edit_pos = 0;

    ui.mode = UI_MODE_DMM;
    ui.overlay = UI_OVERLAY_NONE;
    ui.chrome_visible = 1;
    ui.sleep_ms = 0;
    ui.sleep_due = 0;
    ui.scope_timebase = SCOPE_TIMEBASE_DEFAULT;
    ui.scope_vdiv = 3;
    scope_ch_enabled[0] = 1;
    scope_ch_enabled[1] = 1;
    scope_probe_x10[0] = 0;
    scope_probe_x10[1] = 0;
    scope_vdiv_ch[0] = 3;
    scope_vdiv_ch[1] = 3;
    scope_coupling_dc[0] = 1;
    scope_coupling_dc[1] = 1;
    scope_zero_offset[0] = 0;
    scope_zero_offset[1] = 0;
    scope_auto_zero_active = 0;
    scope_auto_zero_mask = 0;
    scope_auto_zero_stable_count = 0;
    scope_auto_zero_steps_left = 0;
    scope_auto_time_active = 0;
    scope_auto_time_mask = 0;
    scope_auto_time_steps_left = 0;
    scope_auto_channel_mask = 0;
    scope_auto_channel_steps_left = 0;
    scope_auto_channel_second_pass = 0;
    ui.scope_display = SCOPE_DISPLAY_YT;
    ui.scope_cursor_mode = SCOPE_CURSOR_OFF;
    ui.scope_cursor_sel = 0;
    ui.scope_param = SCOPE_PARAM_POSITION;
    scope_clear_menus();
    ui.scope_measure_menu_sel = SCOPE_MEASURE_MENU_VALUE;
    ui.scope_cursor_menu_sel = SCOPE_CURSOR_MENU_MODE;
    ui.scope_move_menu_ms = 0;
    ui.scope_trigger_source = 1;
    ui.scope_trigger_mode = SCOPE_TRIGGER_AUTO;
    ui.scope_trigger_edge = 0;
    ui.scope_trigger_level = 128;
    scope_measure_param = SCOPE_MEASURE_VPP;
    scope_measure_mask[0] = scope_measure_bit(SCOPE_MEASURE_VPP);
    scope_measure_mask[1] = scope_measure_bit(SCOPE_MEASURE_VPP);
    scope_measure_visible = 1;
    scope_ch_pos[0] = 0;
    scope_ch_pos[1] = 0;
    scope_h_pos = 0;
    scope_h_value_pos = 0;
    scope_h_value_timebase = scope_safe_timebase();
    scope_cursor_x[0] = 80;
    scope_cursor_x[1] = 176;
    scope_cursor_y[0] = 86;
    scope_cursor_y[1] = 170;
    for (uint8_t i = 0; i < 2u; ++i) {
        scope_cursor_store_time_from_raw(i);
        scope_cursor_store_level_from_raw(i);
    }
    ui_apply_saved_runtime_settings();
    scope_math_mode = ui_settings.scope_math_mode;
    scope_math_op = ui_settings.scope_math_op;
    scope_fft_src = ui_settings.scope_fft_src;
    scope_math_selected = ui_settings.scope_math_selected;
    scope_fft_window = ui_settings.scope_fft_window;
    scope_fft_display = ui_settings.scope_fft_display;
    scope_hide_traces = ui_settings.scope_hide_traces;
    bode_start_hz = ui_settings.bode_start_hz;
    bode_stop_hz = ui_settings.bode_stop_hz;
    bode_start_unit = freq_unit_fit(bode_start_hz);
    bode_stop_unit = freq_unit_fit(bode_stop_hz);
    bode_steps = bode_clamp_steps(ui_settings.bode_steps);
    ui.dmm_mode = dmm_sanitize_mode(ui_settings.dmm_mode);
    if (ui.dmm_mode >= DMM_MODE_AC_HI_CURR) {
        ui.dmm_mode = DMM_MODE_AUTO;
    }
    ui.auto_range = ui.dmm_mode == DMM_MODE_AUTO ? 1u : 0u;
    ui_settings.dmm_mode = ui.dmm_mode;
    board_buzzer_set_volume(beep_level_percent[ui_settings.beep_level]);
    board_backlight_set_level(brightness_level_percent[ui_settings.brightness_level]);
    dmm_set_mode(ui.dmm_mode);
    dmm_stats_reset();
    ui_switch_mode(start_mode);
    if (start_in_menu) {
        dmm_pause_for_menu_overlay();
        ui.overlay = UI_OVERLAY_MODE_MENU;
        ui.menu_index = (uint8_t)start_mode;
        if (ui.menu_index >= 4u) {
            ui.menu_index = 0;
        }
        ui.chrome_visible = 1;
    }
    battery_snapshot_store();
    ui_render();
}

void cycle_u8(uint8_t *value, uint8_t count, int8_t dir) {
    if (dir > 0) {
        *value = (uint8_t)((*value + 1u) % count);
    } else {
        *value = *value == 0 ? (uint8_t)(count - 1u) : (uint8_t)(*value - 1u);
    }
}

void ui_render_gen_adjust_result(uint8_t render) {
    if (render == 2u) {
        ui_render_gen_preview_params();
    } else if (render == 1u) {
        ui_render_gen_params();
    }
}

void ui_dmm_measurement_updated(void) {
    if (ui.mode == UI_MODE_DMM) {
        dmm_stats_update();
        if (ui.overlay != UI_OVERLAY_NONE) {
            return;
        }
        ui_render_dmm_reading();
    }
}

uint8_t ui_consume_beep_preview(void) {
    uint8_t requested = beep_preview_requested;
    beep_preview_requested = 0;
    return requested;
}

uint8_t ui_auto_sleep_due(void) {
    return ui.sleep_due;
}

uint8_t ui_diode_beep_enabled(void) {
    return ui.mode == UI_MODE_DMM && ui.overlay == UI_OVERLAY_NONE && ui.dmm_mode == DMM_MODE_DIODE;
}

uint8_t ui_live_beep_enabled(void) {
    return ui.mode == UI_MODE_DMM && ui.overlay == UI_OVERLAY_NONE && ui.dmm_mode == DMM_MODE_LIVE;
}

void ui_set_live_wire_detected(uint8_t detected) {
    detected = detected ? 1u : 0u;
    if (dmm_live_wire_alert == detected) {
        return;
    }
    dmm_live_wire_alert = detected;
    if (ui.mode == UI_MODE_DMM && ui.overlay == UI_OVERLAY_NONE) {
        ui_render_dmm_reading();
    }
}

void ui_set_load_sample(uint32_t active_ticks, uint32_t idle_ticks) {
    uint32_t total = active_ticks + idle_ticks;
    if (!total) {
        return;
    }

    uint8_t load = (uint8_t)((active_ticks * 100u + total / 2u) / total);
    if (load > 100u) {
        load = 100;
    }
    ui_load_pct = (uint8_t)(((uint16_t)ui_load_pct * 3u + load + 2u) / 4u);
    if (idle_ticks && ui_last_render_ticks) {
        uint32_t render_x10 = (ui_last_render_ticks * 200u + idle_ticks / 2u) / idle_ticks;
        ui_render_ms_x10 = render_x10 > 999u ? 999u : (uint16_t)render_x10;
    }
    if (load > ui_load_peak_pct) {
        ui_load_peak_pct = load;
    } else if (ui_load_peak_pct > ui_load_pct + 1u) {
        ui_load_peak_pct--;
    } else {
        ui_load_peak_pct = ui_load_pct;
    }
}

void ui_tick(uint32_t elapsed_ms) {
    uint8_t rendered = 0;
    uint8_t battery_changed = 0;
    uint8_t fw_update_changed = 0;
    fw_update_status_t fw_status;
    uint32_t sleep_timeout_ms = settings_sleep_timeout_ms();

    if (sleep_timeout_ms) {
        uint32_t sleep_next = ui.sleep_ms + elapsed_ms;
        if (sleep_next >= sleep_timeout_ms) {
            ui.sleep_ms = sleep_timeout_ms;
            ui.sleep_due = 1;
        } else {
            ui.sleep_ms = sleep_next;
        }
    } else {
        ui.sleep_ms = 0;
        ui.sleep_due = 0;
    }

    uint32_t charger_next = (uint32_t)ui.charger_ms + elapsed_ms;
    if (charger_next >= CHARGER_POLL_MS) {
        ui.charger_ms = 0;
        battery_update_charging_status();
        battery_changed = battery_snapshot_changed();
    } else {
        ui.charger_ms = (uint16_t)charger_next;
    }

    uint32_t battery_next = (uint32_t)ui.battery_ms + elapsed_ms;
    if (battery_next >= BATTERY_MEASURE_MS) {
        ui.battery_ms = 0;
        battery_update();
        battery_changed = (uint8_t)(battery_snapshot_changed() || battery_changed);
    } else {
        ui.battery_ms = (uint16_t)battery_next;
    }

    battery_changed = (uint8_t)(battery_blink_tick(elapsed_ms) || battery_changed);

    fw_update_status(&fw_status);
    if (fw_status.sequence != ui_fw_update_sequence) {
        ui_fw_update_sequence = fw_status.sequence;
        fw_update_changed = 1;
    }

    if (ui.screenshot_overlay_ms) {
        if (elapsed_ms >= ui.screenshot_overlay_ms) {
            ui.screenshot_overlay_ms = 0;
            ui_render();
            rendered = 1;
        } else {
            ui.screenshot_overlay_ms = (uint16_t)(ui.screenshot_overlay_ms - elapsed_ms);
        }
    }

    if (ui.boot_export_overlay_ms) {
        if (elapsed_ms >= ui.boot_export_overlay_ms) {
            ui.boot_export_overlay_ms = 0;
            ui.boot_export_state = BOOT_EXPORT_UI_NONE;
            ui_render();
            rendered = 1;
        } else {
            ui.boot_export_overlay_ms = (uint16_t)(ui.boot_export_overlay_ms - elapsed_ms);
        }
    }

    if (gen_deferred_apply && !bode_siggen_active) {
        if (elapsed_ms >= gen_deferred_apply_ms) {
            gen_apply();
        } else {
            gen_deferred_apply_ms = (uint16_t)(gen_deferred_apply_ms - elapsed_ms);
        }
    }

    if (gen_running && !bode_siggen_active && (gen_sweep_mode != 0 || gen_fm_mode != 0)) {

        if (gen_sweep_mode != 0) {
            gen_sweep_elapsed_ms += elapsed_ms;
            if (gen_sweep_elapsed_ms >= gen_sweep_ms) {
                gen_sweep_elapsed_ms = 0; 
            }
        } else {
            gen_sweep_elapsed_ms = 0;
        }

        if (gen_fm_mode != 0) {
            uint32_t advance = gen_fm_freq_hz * elapsed_ms * 65536u / 1000u;
            gen_fm_phase = (uint16_t)(gen_fm_phase + advance);
        } else {
            gen_fm_phase = 0;
        }

        siggen_set_frequency(gen_get_current_sweep_freq());
    } else {
        gen_sweep_elapsed_ms = 0;
        gen_fm_phase = 0;
    }

    if (ui.overlay != UI_OVERLAY_NONE) {
        if (battery_changed || fw_update_changed) {
            ui_render();
        }
        return;
    }

    if (fw_update_changed) {
        ui_render();
        rendered = 1;
    }

    if (battery_changed) {
        ui_redraw_battery_status();
        rendered = 1;
    }

    if (ui.mode == UI_MODE_SCOPE && scope_any_menu_open() && ui.scope_move_menu_ms) {
        if (elapsed_ms >= ui.scope_move_menu_ms) {
            scope_clear_menus();
            ui.scope_move_menu_ms = 0;
            ui.softkeys_ms = 0;
            ui.scope_move_sel = SCOPE_MOVE_SEL_CHANNEL;
            if (!rendered) {
                ui_render();
                rendered = 1;
            }
        } else {
            ui.scope_move_menu_ms = (uint16_t)(ui.scope_move_menu_ms - elapsed_ms);
        }
    }

    if (ui.chrome_visible) {
        ui.softkeys_ms = 0;
    } else if (ui.softkeys_ms) {
        if (elapsed_ms >= ui.softkeys_ms) {
            ui.softkeys_ms = 0;
            ui_render();
            rendered = 1;
        } else {
            ui.softkeys_ms = (uint16_t)(ui.softkeys_ms - elapsed_ms);
        }
    }

    if (ui.mode == UI_MODE_SCOPE && ui.running) {
        uint16_t frame_ms = scope_frame_interval_ms();
        uint32_t scope_next = (uint32_t)ui.scope_ms + elapsed_ms;
        uint32_t frame_age = (uint32_t)scope_frame_age_ms + elapsed_ms;

        scope_frame_age_ms = frame_age > 60000u ? 60000u : (uint16_t)frame_age;
        if (scope_next >= frame_ms) {
            ui.scope_ms = (uint16_t)(scope_next - frame_ms);
            ui.scope_phase = (uint16_t)(ui.scope_phase + 7u + scope_safe_timebase() * 3u);
            if (scope_poll_frame()) {
                scope_frame_measured_ms = scope_frame_age_ms;
                scope_frame_age_ms = 0;
                
                if (!bode_sweep_service() && !rendered) {
                    ui_render_scope_frame();
                }
            }
        } else {
            ui.scope_ms = (uint16_t)scope_next;
        }
    } else {
        ui.scope_ms = 0;
        scope_frame_age_ms = 0;
    }

    if (!ui.chrome_visible) {
        return;
    }

    uint32_t next = (uint32_t)ui.idle_ms + elapsed_ms;
    if (next >= CHROME_IDLE_MS) {
        ui.chrome_visible = 0;
        ui.idle_ms = 0;
        if (!rendered) {
            ui_render();
        }
    } else {
        ui.idle_ms = (uint16_t)next;
    }
}
