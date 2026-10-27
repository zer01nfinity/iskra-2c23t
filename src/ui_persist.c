// Saving and restoring the UI part of the settings record.
#include "ui_internal.h"

void ui_settings_copy(settings_state_t *dst, const settings_state_t *src) {
    dst->dmm_mode = src->dmm_mode;
    dst->beep_level = src->beep_level;
    dst->brightness_level = src->brightness_level;
    dst->startup_screen = src->startup_screen;
    dst->last_screen = src->last_screen;
    dst->sleep_enabled = src->sleep_enabled;
    dst->language = src->language;
    dst->scope_timebase = src->scope_timebase;
    dst->scope_display = src->scope_display;
    dst->scope_cursor_mode = src->scope_cursor_mode;
    dst->scope_trigger_source = src->scope_trigger_source;
    dst->scope_trigger_mode = src->scope_trigger_mode;
    dst->scope_trigger_edge = src->scope_trigger_edge;
    dst->scope_trigger_level = src->scope_trigger_level;
    dst->scope_afterglow = src->scope_afterglow;
    dst->scope_active_ch = src->scope_active_ch;
    dst->scope_measure_param = src->scope_measure_param;
    dst->scope_measure_visible = src->scope_measure_visible;
    dst->scope_h_value_pos = src->scope_h_value_pos;
    dst->scope_h_value_timebase = src->scope_h_value_timebase;
    dst->scope_math_mode = src->scope_math_mode;
    dst->scope_math_op = src->scope_math_op;
    dst->scope_fft_src = src->scope_fft_src;
    dst->scope_math_selected = src->scope_math_selected;
    dst->scope_fft_window = src->scope_fft_window;
    dst->scope_fft_display = src->scope_fft_display;
    dst->scope_hide_traces = src->scope_hide_traces;
    dst->siggen_wave = src->siggen_wave;
    dst->siggen_param = src->siggen_param;
    dst->siggen_duty_percent = src->siggen_duty_percent;
    dst->siggen_amp_tenths_v = src->siggen_amp_tenths_v;
    dst->siggen_freq_unit = src->siggen_freq_unit;
    dst->siggen_running = src->siggen_running;
    dst->siggen_freq_hz = src->siggen_freq_hz;
    dst->siggen_sweep_mode = src->siggen_sweep_mode;
    dst->siggen_sweep_ms = src->siggen_sweep_ms;
    dst->siggen_sweep_start_hz = src->siggen_sweep_start_hz;
    dst->siggen_sweep_stop_hz = src->siggen_sweep_stop_hz;
    dst->siggen_fm_mode = src->siggen_fm_mode;
    dst->siggen_fm_source = src->siggen_fm_source;
    dst->siggen_fm_freq_hz = src->siggen_fm_freq_hz;
    dst->bode_start_hz = src->bode_start_hz;
    dst->bode_stop_hz = src->bode_stop_hz;
    dst->bode_steps = src->bode_steps;
    for (uint8_t ch = 0; ch < SETTINGS_SCOPE_CHANNEL_COUNT; ++ch) {
        dst->scope_ch_enabled[ch] = src->scope_ch_enabled[ch];
        dst->scope_probe_x10[ch] = src->scope_probe_x10[ch];
        dst->scope_vdiv[ch] = src->scope_vdiv[ch];
        dst->scope_coupling_dc[ch] = src->scope_coupling_dc[ch];
        dst->scope_ch_pos[ch] = src->scope_ch_pos[ch];
        dst->scope_measure_mask[ch] = src->scope_measure_mask[ch];
        for (uint8_t range = 0; range < SETTINGS_SCOPE_RANGE_COUNT; ++range) {
            dst->scope_bias[ch][range] = src->scope_bias[ch][range];
            dst->scope_bias_rate[ch][range] = src->scope_bias_rate[ch][range];
        }
    }
}

void ui_note_runtime_settings(void) {
    scope_sanitize_state();
    gen_prepare_state();

    ui_settings.dmm_mode = ui.dmm_mode;
    ui_settings.scope_timebase = scope_safe_timebase();
    ui_settings.scope_display = scope_safe_display();
    ui_settings.scope_cursor_mode = scope_safe_cursor();
    ui_settings.scope_trigger_source = ui.scope_trigger_source;
    ui_settings.scope_trigger_mode = ui.scope_trigger_mode;
    ui_settings.scope_trigger_edge = ui.scope_trigger_edge ? 1u : 0u;
    ui_settings.scope_trigger_level = ui.scope_trigger_level;
    ui_settings.scope_afterglow = ui.scope_afterglow ? 1u : 0u;
    ui_settings.scope_active_ch = ui.active_ch;
    ui_settings.scope_measure_param = scope_measure_param;
    ui_settings.scope_measure_visible = scope_measure_visible ? 1u : 0u;
    ui_settings.scope_h_value_pos = scope_h_value_pos;
    ui_settings.scope_h_value_timebase = scope_h_value_timebase;
    ui_settings.scope_math_mode = scope_math_mode;
    ui_settings.scope_math_op = scope_math_op;
    ui_settings.scope_fft_src = scope_fft_src;
    ui_settings.scope_math_selected = scope_math_selected;
    ui_settings.scope_fft_window = scope_fft_window;
    ui_settings.scope_fft_display = scope_fft_display;
    ui_settings.scope_hide_traces = scope_hide_traces;
    ui_settings.bode_start_hz = bode_start_hz;
    ui_settings.bode_stop_hz = bode_stop_hz;
    ui_settings.bode_steps = bode_steps;

    for (uint8_t ch = 0; ch < 2u; ++ch) {
        ui_settings.scope_ch_enabled[ch] = scope_ch_enabled[ch] ? 1u : 0u;
        ui_settings.scope_probe_x10[ch] = scope_probe_x10[ch] ? 1u : 0u;
        ui_settings.scope_vdiv[ch] = scope_vdiv_ch[ch];
        ui_settings.scope_coupling_dc[ch] = scope_coupling_dc[ch] ? 1u : 0u;
        ui_settings.scope_ch_pos[ch] = scope_ch_pos[ch];
        ui_settings.scope_measure_mask[ch] = (uint8_t)(scope_measure_mask[ch] & scope_measure_valid_mask());
    }

    ui_settings.siggen_wave = ui.gen_wave;
    ui_settings.siggen_param = ui.gen_param;
    ui_settings.siggen_duty_percent = ui.gen_duty_percent;
    ui_settings.siggen_amp_tenths_v = ui.gen_amp_tenths_v;
    ui_settings.siggen_freq_unit = gen_freq_unit;
    ui_settings.siggen_running = 0;
    ui_settings.siggen_freq_hz = ui.gen_freq_hz;
    ui_settings.siggen_sweep_mode = gen_sweep_mode;
    ui_settings.siggen_sweep_ms = gen_sweep_ms;
    ui_settings.siggen_sweep_start_hz = siggen_sweep_start_hz;
    ui_settings.siggen_sweep_stop_hz = siggen_sweep_stop_hz;
    ui_settings.siggen_fm_mode = gen_fm_mode;
    ui_settings.siggen_fm_source = gen_fm_source;
    ui_settings.siggen_fm_freq_hz = gen_fm_freq_hz;
    settings_note(&ui_settings);
}

void ui_apply_saved_runtime_settings(void) {
    ui.scope_timebase = ui_settings.scope_timebase;
    ui.scope_display = ui_settings.scope_display;
    ui.scope_cursor_mode = ui_settings.scope_cursor_mode;
    ui.scope_trigger_source = ui_settings.scope_trigger_source;
    ui.scope_trigger_mode = ui_settings.scope_trigger_mode;
    ui.scope_trigger_edge = ui_settings.scope_trigger_edge;
    ui.scope_trigger_level = ui_settings.scope_trigger_level;
    ui.scope_afterglow = ui_settings.scope_afterglow;
    ui.active_ch = ui_settings.scope_active_ch;
    scope_measure_param = ui_settings.scope_measure_param;
    scope_measure_visible = ui_settings.scope_measure_visible;
    scope_h_value_pos = ui_settings.scope_h_value_pos;
    scope_h_value_timebase = ui_settings.scope_h_value_timebase;

    for (uint8_t ch = 0; ch < 2u; ++ch) {
        scope_ch_enabled[ch] = ui_settings.scope_ch_enabled[ch];
        scope_probe_x10[ch] = ui_settings.scope_probe_x10[ch];
        scope_vdiv_ch[ch] = ui_settings.scope_vdiv[ch];
        scope_coupling_dc[ch] = ui_settings.scope_coupling_dc[ch];
        scope_ch_pos[ch] = ui_settings.scope_ch_pos[ch];
        scope_measure_mask[ch] = ui_settings.scope_measure_mask[ch];
    }

    ui.gen_wave = ui_settings.siggen_wave;
    ui.gen_param = ui_settings.siggen_param;
    ui.gen_duty_percent = ui_settings.siggen_duty_percent;
    ui.gen_amp_tenths_v = ui_settings.siggen_amp_tenths_v;
    ui.gen_freq_hz = ui_settings.siggen_freq_hz;
    gen_freq_unit = ui_settings.siggen_freq_unit;
    gen_sweep_mode = ui_settings.siggen_sweep_mode;
    gen_sweep_ms = (uint16_t)ui_settings.siggen_sweep_ms;
    siggen_sweep_start_hz = ui_settings.siggen_sweep_start_hz ? ui_settings.siggen_sweep_start_hz : 1u;
    siggen_sweep_stop_hz = ui_settings.siggen_sweep_stop_hz ? ui_settings.siggen_sweep_stop_hz : 1u;
    sweep_start_unit = freq_unit_fit(siggen_sweep_start_hz);
    sweep_stop_unit = freq_unit_fit(siggen_sweep_stop_hz);
    gen_fm_mode = ui_settings.siggen_fm_mode;
    gen_fm_source = ui_settings.siggen_fm_source;
    gen_fm_freq_hz = ui_settings.siggen_fm_freq_hz;
    if (gen_sweep_mode && gen_fm_mode) {
        gen_fm_mode = 0;
    }
    if (gen_fm_freq_hz < 1u || gen_fm_freq_hz > SETTINGS_SIGGEN_FM_MAX_HZ) {
        gen_fm_freq_hz = 5u;
    }
    fm_freq_unit = 0;
    gen_running = 0;
    gen_prepare_state();
    if (ui.gen_wave == SIGGEN_WAVE_ARBITRARY) {
        ui.gen_param = GEN_PARAM_FREQ;
        arb_scan_files();
        if (arb_file_index >= arb_file_count() && arb_file_count() > 0) {
            arb_file_index = 0;
        }
        arb_load_waveform();
    }

    scope_sanitize_state();
    scope_h_pos = scope_h_pos_from_value();
    scope_cursor_time_sync_screen();
    scope_cursor_level_sync_screen();
}

uint32_t settings_sleep_timeout_ms(void) {
    static const uint32_t timeouts_ms[SETTINGS_SLEEP_COUNT] = {
        0u,
        10u * 60u * 1000u,
        20u * 60u * 1000u,
        30u * 60u * 1000u,
    };
    uint8_t sleep = ui_settings.sleep_enabled;
    if (sleep >= SETTINGS_SLEEP_COUNT) {
        return 0;
    }
    return timeouts_ms[sleep];
}
