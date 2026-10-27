// Adapters for the USB remote-control protocol (src/remote.c).
#include "ui_internal.h"

// ===========================================================================
// Remote control API (USB serial). Every call runs in the main loop.
// ===========================================================================

void ui_remote_activity(void) {
    ui.idle_ms = 0;
    ui.sleep_ms = 0;
    ui.sleep_due = 0;
}

uint16_t ui_remote_meter_seq(void) {
    return ui_meter_seq;
}

uint8_t ui_remote_screen(void) {
    if (ui.overlay == UI_OVERLAY_MODE_MENU) {
        return UI_REMOTE_MENU;
    }
    if (ui.overlay == UI_OVERLAY_SETTINGS) {
        return UI_REMOTE_SETTINGS;
    }
    if (ui.mode == UI_MODE_SCOPE) {
        return UI_REMOTE_SCOPE;
    }
    return ui.mode == UI_MODE_GEN ? UI_REMOTE_GEN : UI_REMOTE_DMM;
}

void ui_remote_set_screen(uint8_t screen) {
    ui.idle_ms = 0;
    if (screen == UI_REMOTE_MENU || screen == UI_REMOTE_SETTINGS) {
        dmm_pause_for_menu_overlay();
        ui.overlay = screen == UI_REMOTE_MENU ? UI_OVERLAY_MODE_MENU : UI_OVERLAY_SETTINGS;
        ui.chrome_visible = 1;
    } else {
        ui_mode_t mode = screen == UI_REMOTE_SCOPE ? UI_MODE_SCOPE : (screen == UI_REMOTE_GEN ? UI_MODE_GEN : UI_MODE_DMM);
        ui.overlay = UI_OVERLAY_NONE;
        if (ui.mode != mode) {
            ui_switch_mode(mode);
        }
    }
    ui_render();
}

// Reports what the screen shows (held, relative or range-locked value) plus
// the live chip reading, so a PC sees the same number as the user.
void ui_remote_meter(ui_remote_meter_t *out) {
    uint8_t live = (uint8_t)(ui.mode == UI_MODE_DMM && dmm_has_reading() && dmm_reading_is_real());

    out->mode = ui.dmm_mode;
    out->hold = dmm_hold_active;
    out->rel = dmm_rel_active;
    out->range_locked = dmm_range.active;
    out->valid = (uint8_t)(ui.mode == UI_MODE_DMM && (live || dmm_hold_active));
    out->value = out->valid ? dmm_display_value() : "";
    out->numeric = (uint8_t)(out->valid && text_is_number(out->value));
    out->unit = out->numeric ? dmm_display_unit() : "";
    out->raw = live ? dmm_value_text_honest() : "";
    out->raw_unit = live && dmm_value_is_numeric() ? dmm_unit_text() : "";
    out->hazard = live ? dmm_voltage_warning_level() : 0u;
}

ui_remote_status_t ui_remote_set_meter_mode(uint8_t mode) {
    mode = dmm_sanitize_mode(mode);
    if (ui.mode != UI_MODE_DMM || ui.overlay != UI_OVERLAY_NONE) {
        ui_remote_set_screen(UI_REMOTE_DMM);
    }
    ui.dmm_mode = mode;
    ui.auto_range = mode == DMM_MODE_AUTO ? 1u : 0u;
    dmm_apply_selected_mode();
    if (mode == DMM_MODE_AUTO) {
        dmm_set_mode(DMM_MODE_AUTO);
    }
    ui_render();
    return UI_REMOTE_OK;
}

void ui_remote_stats(ui_remote_stats_t *out) {
    out->valid = dmm_stats.valid;
    out->count = dmm_stats.valid ? dmm_stats.count : 0u;
    out->unit = dmm_stats.valid ? meter_unit_name(dmm_stats.unit) : "";
    meter_stats_format(&dmm_stats, 0, out->min);
    meter_stats_format(&dmm_stats, 1, out->avg);
    meter_stats_format(&dmm_stats, 2, out->max);
}

void ui_remote_stats_reset(void) {
    dmm_stats_reset();
    if (ui.mode == UI_MODE_DMM) {
        ui_render_local_change();
    }
}

ui_remote_status_t ui_remote_meter_flag(uint8_t flag, uint8_t on) {
    uint8_t current;
    on = on ? 1u : 0u;
    if (ui.mode != UI_MODE_DMM || ui.overlay != UI_OVERLAY_NONE) {
        return UI_REMOTE_E_STATE;
    }
    current = flag == UI_REMOTE_FLAG_HOLD ? dmm_hold_active : (flag == UI_REMOTE_FLAG_REL ? dmm_rel_active : dmm_range.active);
    if (current != on) {
        if (flag == UI_REMOTE_FLAG_HOLD) {
            dmm_toggle_hold();
        } else if (flag == UI_REMOTE_FLAG_REL) {
            dmm_toggle_relative();
        } else {
            dmm_toggle_range_lock();
        }
        ui_render_local_change();
    }
    current = flag == UI_REMOTE_FLAG_HOLD ? dmm_hold_active : (flag == UI_REMOTE_FLAG_REL ? dmm_rel_active : dmm_range.active);
    return current == on ? UI_REMOTE_OK : UI_REMOTE_E_STATE;
}

void ui_remote_gen(ui_remote_gen_t *out) {
    out->wave = ui.gen_wave;
    out->freq_hz = ui.gen_freq_hz;
    out->duty_percent = ui.gen_duty_percent;
    out->amp_tenths_v = ui.gen_amp_tenths_v;
    out->output_on = (uint8_t)(gen_running ? 1u : 0u);
    out->sweep_mode = gen_sweep_mode;
    out->fm_mode = gen_fm_mode;
}

ui_remote_status_t ui_remote_set_gen(const ui_remote_gen_t *in, uint8_t fields) {
    if (bode_siggen_active) {
        return UI_REMOTE_E_BUSY;   // the Bode sweep drives the generator
    }
    if ((fields & UI_REMOTE_GEN_WAVE) && in->wave >= SIGGEN_WAVE_COUNT) {
        return UI_REMOTE_E_RANGE;
    }
    if ((fields & UI_REMOTE_GEN_FREQ) && (in->freq_hz < GEN_MIN_FREQ_HZ || in->freq_hz > GEN_MAX_FREQ_HZ)) {
        return UI_REMOTE_E_RANGE;
    }
    if ((fields & UI_REMOTE_GEN_DUTY) && (in->duty_percent < 1u || in->duty_percent > 100u)) {
        return UI_REMOTE_E_RANGE;
    }
    if ((fields & UI_REMOTE_GEN_AMP) && (in->amp_tenths_v < 1u || in->amp_tenths_v > 33u)) {
        return UI_REMOTE_E_RANGE;
    }
    if (fields & UI_REMOTE_GEN_WAVE) {
        ui.gen_wave = in->wave;
        gen_normalize_param();
        if (ui.gen_wave == SIGGEN_WAVE_ARBITRARY) {
            arb_scan_files();
            arb_load_waveform();
        }
    }
    if (fields & UI_REMOTE_GEN_FREQ) {
        ui.gen_freq_hz = in->freq_hz;
        gen_freq_sync_editor_unit();
    }
    if (fields & UI_REMOTE_GEN_DUTY) {
        ui.gen_duty_percent = in->duty_percent;
    }
    if (fields & UI_REMOTE_GEN_AMP) {
        ui.gen_amp_tenths_v = in->amp_tenths_v;
    }
    if (fields & UI_REMOTE_GEN_OUTPUT) {
        gen_running = in->output_on ? 1u : 0u;
        if (ui.mode == UI_MODE_GEN) {
            ui.running = gen_running;
        }
    }
    gen_prepare_state();
    gen_apply();
    if (ui.mode == UI_MODE_GEN && ui.overlay == UI_OVERLAY_NONE) {
        ui_render_mode_content();
    } else {
        ui_redraw_battery_status();   // status tags (OUT / SWP / FM)
    }
    return UI_REMOTE_OK;
}

ui_remote_status_t ui_remote_scope_run(uint8_t run) {
    if (ui.mode != UI_MODE_SCOPE) {
        return UI_REMOTE_E_STATE;
    }
    ui.running = run ? 1u : 0u;
    if (ui.running) {
        scope_hw_arm();
    }
    ui_render_mode_content();
    return UI_REMOTE_OK;
}

uint8_t ui_remote_scope_running(void) {
    return (uint8_t)(ui.mode == UI_MODE_SCOPE && ui.running);
}

uint8_t ui_remote_wave_begin(uint32_t *size) {
    if (!scope_csv_prepare()) {
        return 0;
    }
    *size = scope_csv_size();
    return 1;
}

uint8_t ui_remote_wave_read(uint32_t offset, uint8_t *dst, uint16_t len) {
    return scope_csv_render(offset, dst, len);
}

void ui_remote_system(ui_remote_system_t *out) {
    out->load_pct = ui_load_pct;
    out->load_peak_pct = ui_load_peak_pct;
    out->render_ms_x10 = ui_render_ms_x10;
    out->frame_ms_x10 = ui.mode == UI_MODE_SCOPE && scope_frame_measured_ms < 6000u ?
        (uint16_t)(scope_frame_measured_ms * 10u) : 0u;
    out->battery_mv = battery_millivolts();
    out->battery_pct = battery_percent();
    out->charging = battery_is_charging() ? 1u : 0u;
}

void ui_remote_log(ui_remote_log_t *out) {
    dmm_log_status(&out->active, &out->interval_s, &out->samples, &out->files);
}

ui_remote_status_t ui_remote_log_start(uint16_t interval_s) {
    if (interval_s < 1u || interval_s > DMM_LOG_INTERVAL_MAX_S) {
        return UI_REMOTE_E_RANGE;
    }
    if (ui.mode != UI_MODE_DMM) {
        return UI_REMOTE_E_STATE;
    }
    if (dmm_log_active() && !dmm_log_end()) {
        return UI_REMOTE_E_STORAGE;
    }
    (void)dmm_log_begin(interval_s);
    ui_render();
    return UI_REMOTE_OK;
}

ui_remote_status_t ui_remote_log_stop(void) {
    uint8_t ok = dmm_log_end();
    ui_render();
    return ok ? UI_REMOTE_OK : UI_REMOTE_E_STORAGE;
}

uint8_t ui_remote_bode_begin(uint32_t *size) {
    if (!bode_csv_prepare()) {
        return 0;
    }
    *size = bode_csv_size();
    return 1;
}

uint8_t ui_remote_bode_read(uint32_t offset, uint8_t *dst, uint16_t len) {
    return bode_csv_render(offset, dst, len);
}

const char *ui_remote_version(void) {
    return FIRMWARE_VERSION_TEXT;
}

const char *ui_remote_hw(void) {
    return HW_TARGET_NAME;
}

void ui_remote_tools(ui_remote_tools_t *out) {
    scr_dmm_view_t v;
    dmm_build_view(&v);
    out->tol_step = dmm_tol_step;
    dmm_tol_format(dmm_tol_step, out->tol);
    out->dev_valid = v.dev_valid;
    text_copy(out->dev, v.dev_valid ? v.dev : "", sizeof(out->dev));
    out->sort = v.sort;
    out->eseries_valid = v.eseries_valid;
    text_copy(out->e24, v.eseries_valid ? v.e24 : "", sizeof(out->e24));
    text_copy(out->e96, v.eseries_valid ? v.e96 : "", sizeof(out->e96));
    out->breaks_armed = v.breaks_valid;
    out->breaks = v.breaks;
}

ui_remote_status_t ui_remote_set_tolerance(uint16_t tenths_pct) {
    for (uint8_t step = 0; step < DMM_TOL_COUNT; ++step) {
        if (dmm_tol_centi_pct(step) == (uint32_t)tenths_pct * 10u) {
            dmm_tol_set_step(step);
            if (ui.mode == UI_MODE_DMM && ui.overlay == UI_OVERLAY_NONE) {
                ui_render_local_change();
            }
            return UI_REMOTE_OK;
        }
    }
    return UI_REMOTE_E_RANGE;
}
