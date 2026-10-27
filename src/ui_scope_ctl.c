// Oscilloscope controls: menus, cursors, trigger, auto-zero and auto-setup.
#include "ui_internal.h"

static void scope_step_measure_param(int8_t dir);
static void scope_toggle_measure_for_channel(uint8_t idx);
static void scope_toggle_measure_visible(void);
static uint8_t scope_auto_channel_tune_vdiv(uint8_t idx);
static void scope_set_channel_pos_from_avg(uint8_t idx);

static void scope_cycle_display(int8_t dir) {
    cycle_u8(&ui.scope_display, SCOPE_DISPLAY_COUNT, dir);
    scope_trigger_locked = 0;
    scope_roll_trigger_reset();
    scope_trace_invalidate();
}

static void scope_cycle_cursor(void) {
    if (scope_fft_src == SCOPE_FFT_BODE) {
        if (ui.scope_cursor_mode == SCOPE_CURSOR_OFF) {
            ui.scope_cursor_mode = SCOPE_CURSOR_BODE;
            bode_cursor_sub = 0;
        } else if (bode_cursor_sub == 0u) {
            bode_cursor_sub = 1;
        } else if (bode_cursor_sub == 1u) {
            bode_cursor_sub = 2;
        } else {
            ui.scope_cursor_mode = SCOPE_CURSOR_OFF;
        }
    } else if (scope_fft_is_spectrum()) {
        if (ui.scope_cursor_mode == SCOPE_CURSOR_OFF) {
            ui.scope_cursor_mode = SCOPE_CURSOR_TIME;
        } else {
            ui.scope_cursor_mode = SCOPE_CURSOR_OFF;
        }
    } else {
        cycle_u8(&ui.scope_cursor_mode, SCOPE_CURSOR_COUNT, 1);
    }
    if (ui.scope_cursor_mode == SCOPE_CURSOR_TIME) {
        scope_cursor_time_sync_screen();
    } else if (ui.scope_cursor_mode == SCOPE_CURSOR_LEVEL) {
        scope_cursor_level_sync_screen();
    }
    scope_trace_invalidate();
}

void scope_step_cursor_menu(int8_t dir) {
    if (ui.scope_cursor_menu_sel < SCOPE_CURSOR_MENU_MODE ||
        ui.scope_cursor_menu_sel > SCOPE_CURSOR_MENU_SECOND) {
        ui.scope_cursor_menu_sel = SCOPE_CURSOR_MENU_MODE;
    } else if (dir > 0) {
        ui.scope_cursor_menu_sel = ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_SECOND ?
            SCOPE_CURSOR_MENU_MODE :
            (uint8_t)(ui.scope_cursor_menu_sel + 1u);
    } else {
        ui.scope_cursor_menu_sel = ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_MODE ?
            SCOPE_CURSOR_MENU_SECOND :
            (uint8_t)(ui.scope_cursor_menu_sel - 1u);
    }
    if (ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_FIRST) {
        ui.scope_cursor_sel = 0;
    } else if (ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_SECOND) {
        ui.scope_cursor_sel = 1;
    }
}

void scope_step_measure_menu(int8_t dir) {
    if (ui.scope_measure_menu_sel >= SCOPE_MEASURE_MENU_COUNT) {
        ui.scope_measure_menu_sel = SCOPE_MEASURE_MENU_VALUE;
    } else if (dir > 0) {
        ui.scope_measure_menu_sel = (uint8_t)((ui.scope_measure_menu_sel + 1u) % SCOPE_MEASURE_MENU_COUNT);
    } else {
        ui.scope_measure_menu_sel = ui.scope_measure_menu_sel == 0u ?
            (uint8_t)(SCOPE_MEASURE_MENU_COUNT - 1u) :
            (uint8_t)(ui.scope_measure_menu_sel - 1u);
    }
}

void scope_select_measure_menu_item(uint8_t item) {
    if (item >= SCOPE_MEASURE_MENU_COUNT) {
        item = SCOPE_MEASURE_MENU_VALUE;
    }
    ui.scope_measure_menu_sel = item;
}

static void scope_activate_measure_menu_item(void);

// F key under a measurement chip: select it, or act on it when already selected.
static void scope_select_or_activate_measure_item(uint8_t item) {
    if (ui.scope_measure_menu_sel == item) {
        scope_activate_measure_menu_item();
    } else {
        scope_select_measure_menu_item(item);
    }
}

static void scope_activate_measure_menu_item(void) {
    if (ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_CH1) {
        scope_toggle_measure_for_channel(0);
    } else if (ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_CH2) {
        scope_toggle_measure_for_channel(1);
    } else if (ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_VISIBLE) {
        scope_toggle_measure_visible();
    } else {
        scope_step_measure_param(1);
    }
}

void scope_adjust_measure_menu_item(int8_t dir) {
    if (ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_VALUE) {
        scope_step_measure_param(dir);
    } else {
        (void)dir;
        scope_activate_measure_menu_item();
    }
}

void scope_select_cursor_menu_item(uint8_t item) {
    if (item < SCOPE_CURSOR_MENU_MODE || item > SCOPE_CURSOR_MENU_SECOND) {
        item = SCOPE_CURSOR_MENU_MODE;
    }
    if (item == SCOPE_CURSOR_MENU_MODE && ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_MODE) {
        scope_cycle_cursor();
    }
    ui.scope_cursor_menu_sel = item;
    if (item == SCOPE_CURSOR_MENU_FIRST) {
        ui.scope_cursor_sel = 0;
    } else if (item == SCOPE_CURSOR_MENU_SECOND) {
        ui.scope_cursor_sel = 1;
    }
}

static void scope_step_param_order(const uint8_t *order, uint8_t count, int8_t dir) {
    uint8_t idx = 0;
    uint8_t found = 0;

    for (uint8_t i = 0; i < count; ++i) {
        if (order[i] == ui.scope_param) {
            idx = i;
            found = 1;
            break;
        }
    }
    if (!found) {
        idx = 0;
    } else if (dir > 0) {
        idx = (uint8_t)((idx + 1u) % count);
    } else {
        idx = idx == 0 ? (uint8_t)(count - 1u) : (uint8_t)(idx - 1u);
    }
    ui.scope_param = order[idx];
}

void scope_step_param(int8_t dir) {
    scope_sanitize_state();
    if (ui.scope_channel_menu) {
        scope_step_param_order(scope_channel_param_order,
                               (uint8_t)sizeof(scope_channel_param_order),
                               dir);
    } else if (ui.scope_trigger_menu) {
        scope_step_param_order(scope_trigger_param_order,
                               (uint8_t)sizeof(scope_trigger_param_order),
                               dir);
    } else {
        scope_step_param_order(scope_global_param_order,
                               (uint8_t)sizeof(scope_global_param_order),
                               dir);
    }
}

static int8_t scope_rescale_h_pos_for_timebase(int8_t pos, uint32_t old_unit_ns, uint32_t new_unit_ns) {
    uint8_t negative = 0;
    uint8_t mag;
    uint32_t whole;
    uint32_t rem_step;
    uint32_t rem = 0;

    if (!pos || !old_unit_ns || !new_unit_ns) {
        return 0;
    }
    if (pos < 0) {
        negative = 1;
        mag = (uint8_t)(-pos);
    } else {
        mag = (uint8_t)pos;
    }

    whole = old_unit_ns / new_unit_ns;
    rem_step = old_unit_ns % new_unit_ns;
    if (whole > (uint32_t)SCOPE_H_POS_LIMIT / mag) {
        return negative ? (int8_t)-SCOPE_H_POS_LIMIT : (int8_t)SCOPE_H_POS_LIMIT;
    }

    whole *= mag;
    for (uint8_t i = 0; i < mag; ++i) {
        rem += rem_step;
        if (rem >= new_unit_ns) {
            rem -= new_unit_ns;
            ++whole;
            if (whole >= SCOPE_H_POS_LIMIT) {
                return negative ? (int8_t)-SCOPE_H_POS_LIMIT : (int8_t)SCOPE_H_POS_LIMIT;
            }
        }
    }
    if (rem >= (new_unit_ns + 1u) / 2u) {
        ++whole;
    }
    if (whole > SCOPE_H_POS_LIMIT) {
        whole = SCOPE_H_POS_LIMIT;
    }
    return negative ? (int8_t)-(int8_t)whole : (int8_t)whole;
}

int8_t scope_h_pos_from_value(void) {
    uint8_t value_timebase = scope_h_value_timebase < SCOPE_TIMEBASE_COUNT ?
        scope_h_value_timebase :
        scope_safe_timebase();

    return scope_rescale_h_pos_for_timebase(scope_h_value_pos,
                                            scope_timebase_unit_ns[value_timebase],
                                            scope_timebase_unit_ns[scope_safe_timebase()]);
}

void scope_step_timebase(int8_t dir) {
    scope_auto_time_active = 0;
    scope_auto_time_mask = 0;
    scope_auto_time_steps_left = 0;
    scope_auto_channel_mask = 0;
    scope_auto_channel_steps_left = 0;
    scope_auto_channel_second_pass = 0;
    cycle_u8(&ui.scope_timebase, SCOPE_TIMEBASE_COUNT, dir);
    scope_h_pos = scope_h_pos_from_value();
    scope_cursor_time_sync_screen();
    scope_apply_settings();
}

static void scope_adjust_cursor_steps(int8_t dir, uint8_t step) {
    uint8_t *value;
    if (scope_fft_src == SCOPE_FFT_BODE && ui.scope_cursor_mode == SCOPE_CURSOR_BODE) {
        value = (bode_cursor_sub == 0u) ?
            &scope_cursor_x[ui.scope_cursor_sel] :
            &scope_cursor_y[ui.scope_cursor_sel];
    } else {
        value = ui.scope_cursor_mode == SCOPE_CURSOR_LEVEL ?
            &scope_cursor_y[ui.scope_cursor_sel] :
            &scope_cursor_x[ui.scope_cursor_sel];
    }
    int16_t next = (int16_t)*value + (int16_t)(dir * (int8_t)step);

    if (next < 0) {
        next = 0;
    } else if (next > 255) {
        next = 255;
    }
    *value = (uint8_t)next;
    if (ui.scope_cursor_mode == SCOPE_CURSOR_LEVEL) {
        scope_cursor_store_level_from_raw(ui.scope_cursor_sel);
    } else if (ui.scope_cursor_mode != SCOPE_CURSOR_BODE || scope_fft_src != SCOPE_FFT_BODE) {
        scope_cursor_store_time_from_raw(ui.scope_cursor_sel);
    }
    scope_trace_invalidate();
}

static void scope_adjust_cursor(int8_t dir) {
    scope_adjust_cursor_steps(dir, 5);
}

void scope_adjust_cursor_menu_value(int8_t dir, uint8_t repeat) {
    uint8_t step = repeat ? 6u : 2u;

    if (ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_MODE) {
        scope_cycle_cursor();
        return;
    }
    if (scope_fft_src == SCOPE_FFT_BODE && ui.scope_cursor_mode == SCOPE_CURSOR_BODE) {
        if (ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_FIRST) {
            ui.scope_cursor_sel = 0;
        } else if (ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_SECOND) {
            ui.scope_cursor_sel = 1;
        }
        if (bode_cursor_sub != 0u) {
            dir = (int8_t)-dir;
        }
        scope_adjust_cursor_steps(dir, step);
        return;
    }

    if (ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_MODE) {
        scope_cycle_cursor();
        return;
    }
    if (ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_FIRST) {
        ui.scope_cursor_sel = 0;
    } else if (ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_SECOND) {
        ui.scope_cursor_sel = 1;
    } else {
        return;
    }
    if (ui.scope_cursor_mode == SCOPE_CURSOR_OFF) {
        ui.scope_cursor_mode = SCOPE_CURSOR_TIME;
    }
    if (ui.scope_cursor_mode == SCOPE_CURSOR_LEVEL) {
        dir = (int8_t)-dir;
    }
    scope_adjust_cursor_steps(dir, step);
}

static void scope_adjust_active_channel_zero(int8_t dir) {
    uint8_t idx = ui.active_ch == 2u ? 1u : 0u;
    int16_t next = (int16_t)(scope_zero_offset[idx] + dir * SCOPE_ZERO_STEP);

    scope_auto_zero_active = 0;
    if (next < -100) {
        next = -100;
    } else if (next > 100) {
        next = 100;
    }
    scope_zero_offset[idx] = next;
    scope_apply_settings();
}

void scope_adjust_active_channel_pos(int8_t dir) {
    uint8_t idx = ui.active_ch == 2u ? 1u : 0u;
    int16_t next = (int16_t)scope_ch_pos[idx] - dir;

    scope_ch_pos[idx] = scope_clamp_channel_pos(idx, next);
    ui.scope_move_sel = SCOPE_MOVE_SEL_Y;
    scope_trace_invalidate();
}

void scope_adjust_h_pos(int8_t dir) {
    int16_t next = (int16_t)scope_h_pos + dir;

    if (next < -SCOPE_H_POS_LIMIT) {
        next = -SCOPE_H_POS_LIMIT;
    } else if (next > SCOPE_H_POS_LIMIT) {
        next = SCOPE_H_POS_LIMIT;
    }
    scope_h_pos = (int8_t)next;
    scope_h_value_pos = scope_h_pos;
    scope_h_value_timebase = scope_safe_timebase();
    ui.scope_move_sel = SCOPE_MOVE_SEL_X;
    scope_trigger_locked = 0;
    scope_roll_trigger_reset();
    scope_trace_invalidate();
}

void scope_transient_menu_touch(void) {
    ui.scope_move_menu_ms = ui.scope_move_mode ? SCOPE_MOVE_MENU_MS : SCOPE_CHANNEL_MENU_MS;
}

static void scope_reset_move_positions(void) {
    uint8_t idx = ui.active_ch == 2u ? 1u : 0u;
    int16_t pos = (int16_t)(scope_visible_grid_mid_y() - scope_channel_base_center_for(idx));

    scope_ch_pos[idx] = scope_clamp_channel_pos(idx, pos);
    scope_h_pos = 0;
    scope_h_value_pos = 0;
    scope_h_value_timebase = scope_safe_timebase();
    ui.scope_move_sel = SCOPE_MOVE_SEL_ZERO;
    scope_trigger_locked = 0;
    scope_roll_trigger_reset();
    scope_trace_invalidate();
}

void scope_select_or_reset_move_zero(void) {
    if (ui.scope_move_sel == SCOPE_MOVE_SEL_ZERO) {
        scope_reset_move_positions();
    } else {
        ui.scope_move_sel = SCOPE_MOVE_SEL_ZERO;
    }
}

static void scope_cycle_move_channel(void) {
    scope_clear_menus();
    ui.scope_move_mode = 1u;
    ui.active_ch = ui.active_ch == 2u ? 1u : 2u;
    scope_cursor_level_sync_screen();
    scope_ch_enabled[ui.active_ch == 2u ? 1u : 0u] = 1u;
    ui.scope_move_sel = SCOPE_MOVE_SEL_CHANNEL;
    ui.scope_param = SCOPE_PARAM_POSITION;
    scope_transient_menu_touch();
    softkeys_flash_for(SCOPE_MOVE_MENU_MS);
}

void scope_move_key_in_menu(void) {
    if (ui.scope_move_sel == SCOPE_MOVE_SEL_CHANNEL) {
        scope_cycle_move_channel();
    } else {
        ui.scope_move_sel = SCOPE_MOVE_SEL_CHANNEL;
    }
}

void scope_open_move_mode(void) {
    scope_clear_menus();
    ui.scope_move_mode = 1u;
    ui.scope_param = SCOPE_PARAM_POSITION;
    ui.scope_move_sel = SCOPE_MOVE_SEL_CHANNEL;
    scope_ch_enabled[ui.active_ch == 2u ? 1u : 0u] = 1u;
    scope_transient_menu_touch();
    softkeys_flash_for(SCOPE_MOVE_MENU_MS);
}

void scope_close_cursor_menu(void) {
    ui.scope_cursor_menu = 0;
    ui.scope_move_menu_ms = 0;
    ui.softkeys_ms = 0;
    ui.scope_cursor_menu_sel = SCOPE_CURSOR_MENU_MODE;
}

void scope_open_cursor_menu(void) {
    scope_clear_menus();
    ui.scope_cursor_menu = 1u;
    ui.scope_cursor_menu_sel = SCOPE_CURSOR_MENU_MODE;
    ui.scope_param = SCOPE_PARAM_CURSOR;
    scope_transient_menu_touch();
    softkeys_flash_for(SCOPE_CHANNEL_MENU_MS);
}

static void scope_toggle_active_channel_enabled(void) {
    uint8_t idx = ui.active_ch == 2u ? 1u : 0u;

    scope_ch_enabled[idx] ^= 1u;
    scope_trace_invalidate();
}

static void scope_toggle_active_channel_probe(void) {
    uint8_t idx = ui.active_ch == 2u ? 1u : 0u;

    scope_probe_x10[idx] ^= 1u;
    scope_cursor_level_sync_screen();
    scope_trace_invalidate();
}

void scope_cycle_active_channel_vdiv(int8_t dir) {
    uint8_t idx = ui.active_ch == 2u ? 1u : 0u;

    cycle_u8(&scope_vdiv_ch[idx], SCOPE_VDIV_COUNT, dir);
    scope_auto_channel_mask = 0;
    scope_auto_channel_steps_left = 0;
    scope_auto_channel_second_pass = 0;
    ui.scope_vdiv = scope_safe_vdiv();
    scope_cursor_level_sync_screen();
    scope_apply_settings_keep_frame(0);
    scope_hw_arm();
}

static void scope_toggle_active_channel_coupling(void) {
    uint8_t idx = ui.active_ch == 2u ? 1u : 0u;

    scope_coupling_dc[idx] ^= 1u;
    scope_apply_settings();
}

static void scope_cycle_trigger_source(int8_t dir) {
    (void)dir;
    ui.scope_trigger_source = ui.scope_trigger_source == 2u ? 1u : 2u;
    scope_ch_enabled[scope_trigger_source_index()] = 1u;
    scope_trigger_locked = 0;
    scope_roll_trigger_reset();
    scope_trace_invalidate();
}

static void scope_adjust_trigger_level_steps(int8_t dir, uint8_t step) {
    int16_t next = (int16_t)ui.scope_trigger_level + (int16_t)(dir * step);

    if (next < 12) {
        next = 12;
    } else if (next > 243) {
        next = 243;
    }
    ui.scope_trigger_level = (uint8_t)next;
    scope_trigger_locked = 0;
    scope_roll_trigger_reset();
    scope_trace_invalidate();
}

static void scope_adjust_trigger_level(int8_t dir) {
    scope_adjust_trigger_level_steps(dir, 1);
}

void scope_adjust_trigger_level_key(int8_t dir, uint8_t repeat) {
    scope_adjust_trigger_level_steps((int8_t)-dir, repeat ? 3u : 1u);
}

static void scope_cycle_trigger_mode(int8_t dir) {
    cycle_u8(&ui.scope_trigger_mode, SCOPE_TRIGGER_COUNT, dir);
    scope_trigger_locked = 0;
    scope_roll_trigger_reset();
    scope_trace_invalidate();
}

static void scope_toggle_trigger_edge(void) {
    ui.scope_trigger_edge ^= 1u;
    scope_trigger_locked = 0;
    scope_roll_trigger_reset();
    scope_trace_invalidate();
}

static void scope_step_measure_param(int8_t dir) {
    cycle_u8(&scope_measure_param, SCOPE_MEASURE_COUNT, dir);
}

static void scope_toggle_measure_for_channel(uint8_t idx) {
    if (idx >= 2u) {
        idx = 0;
    }
    scope_measure_mask[idx] ^= scope_measure_bit(scope_measure_param);
}

static void scope_toggle_measure_visible(void) {
    scope_measure_visible ^= 1u;
}

void scope_open_measure_menu(void) {
    scope_clear_menus();
    ui.scope_measure_menu = 1;
    ui.scope_measure_menu_sel = SCOPE_MEASURE_MENU_VISIBLE;
    ui.scope_param = SCOPE_PARAM_MEASURE;
    scope_transient_menu_touch();
    softkeys_flash_for(SCOPE_CHANNEL_MENU_MS);
}

void scope_close_measure_menu(void) {
    ui.scope_measure_menu = 0;
    ui.scope_move_menu_ms = 0;
    ui.softkeys_ms = 0;
    ui.scope_param = SCOPE_PARAM_MEASURE;
}

void scope_open_trigger_menu(uint8_t param) {
    scope_clear_menus();
    ui.scope_trigger_menu = 1;
    if (!scope_param_is_trigger(param)) {
        param = SCOPE_PARAM_TRIG_TYPE;
    }
    ui.scope_param = param;
    scope_ch_enabled[scope_trigger_source_index()] = 1u;
    scope_transient_menu_touch();
    softkeys_flash_for(SCOPE_CHANNEL_MENU_MS);
}

void scope_close_trigger_menu(void) {
    ui.scope_trigger_menu = 0;
    ui.scope_move_menu_ms = 0;
    ui.softkeys_ms = 0;
    ui.scope_param = SCOPE_PARAM_TRIGGER;
}

uint8_t scope_auto_zero_long_mask(void) {
    if (ui.scope_channel_menu) {
        return (uint8_t)(ui.active_ch == 2u ? 0x02u : 0x01u);
    }
    return 0x03u;
}

static void scope_apply_zero_offsets_only(void) {
    scope_hw_set_offsets(scope_bias_dac_for_channel(0), scope_bias_dac_for_channel(1));
}

static uint8_t scope_auto_zero_channel_step(uint8_t idx) {
    uint8_t range = scope_channel_range_index(idx);
    int16_t delta = (int16_t)scope_avg_raw[idx] - 128;
    uint16_t bias = ui_settings.scope_bias[idx][range];
    uint8_t mag = (uint8_t)(delta < 0 ? -delta : delta);
    uint8_t step;

    if (mag <= 2u) {
        return 0;
    }
    step = mag >= 40u ? 4u : (mag >= 20u ? 2u : 1u);
    if (delta > 0) {
        bias = bias > step ? (uint16_t)(bias - step) : 0u;
    } else {
        bias = bias + step > 4095u ? 4095u : (uint16_t)(bias + step);
    }
    if (bias == ui_settings.scope_bias[idx][range]) {
        return 0;
    }
    ui_settings.scope_bias[idx][range] = bias;
    return 1;
}

void scope_auto_zero_begin(uint8_t mask) {
    if (!scope_hw_enabled()) {
        return;
    }
    mask &= 0x03u;
    if (!mask) {
        mask = 0x03u;
    }
    if (mask & 0x01u) {
        scope_zero_offset[0] = 0;
        scope_ch_enabled[0] = 1;
    }
    if (mask & 0x02u) {
        scope_zero_offset[1] = 0;
        scope_ch_enabled[1] = 1;
    }
    scope_auto_zero_mask = mask;
    scope_auto_zero_stable_count = 0;
    scope_auto_zero_active = 1;
    scope_auto_zero_steps_left = 120;
    scope_auto_channel_mask = 0;
    scope_auto_channel_steps_left = 0;
    scope_auto_channel_second_pass = 0;
    scope_trigger_offset = 0;
    scope_trigger_locked = 0;
    ui.running = 1;
    scope_clear_menus();
    ui.scope_move_menu_ms = 0;
    ui.chrome_visible = 0;
    scope_apply_zero_offsets_only();
    scope_hw_arm();
}

void scope_auto_zero_service(void) {
    uint8_t changed;

    if (!scope_auto_zero_active || !scope_frame_valid) {
        return;
    }
    changed = 0;
    if (scope_auto_zero_mask & 0x01u) {
        changed = (uint8_t)(changed | scope_auto_zero_channel_step(0));
    }
    if (scope_auto_zero_mask & 0x02u) {
        changed = (uint8_t)(changed | scope_auto_zero_channel_step(1));
    }
    if (scope_auto_zero_steps_left) {
        --scope_auto_zero_steps_left;
    }
    if (changed) {
        scope_auto_zero_stable_count = 0;
        settings_note(&ui_settings);
        scope_apply_zero_offsets_only();
    } else if (scope_auto_zero_stable_count < 30u) {
        ++scope_auto_zero_stable_count;
    }
    if (scope_auto_zero_stable_count >= 12u || !scope_auto_zero_steps_left) {
        scope_auto_zero_active = 0;
        scope_auto_zero_mask = 0;
    }
}

static uint8_t scope_channel_pp_raw(uint8_t idx) {
    return (uint8_t)(scope_max_raw[idx] - scope_min_raw[idx]);
}

uint8_t scope_channel_mid_raw(uint8_t idx) {
    if (idx >= 2u) {
        idx = 0;
    }
    return (uint8_t)(((uint16_t)scope_min_raw[idx] + (uint16_t)scope_max_raw[idx]) / 2u);
}

static uint8_t scope_raw_crossed_level(uint8_t prev, uint8_t cur, uint8_t level, uint8_t falling) {
    if (falling) {
        return prev >= level && cur < level;
    }
    return prev <= level && cur > level;
}

static uint8_t scope_auto_find_edge(uint8_t idx,
                                    uint16_t start,
                                    uint16_t end,
                                    uint8_t level,
                                    uint8_t falling,
                                    uint16_t *pos) {
    if (!pos || idx >= 2u || start < 1u) {
        return 0;
    }
    if (end > SCOPE_SAMPLE_COUNT) {
        end = SCOPE_SAMPLE_COUNT;
    }
    for (uint16_t i = start; i < end; ++i) {
        uint8_t prev = scope_samples[(uint16_t)((i - 1u) * 2u + idx)];
        uint8_t cur = scope_samples[(uint16_t)(i * 2u + idx)];
        if (scope_raw_crossed_level(prev, cur, level, falling)) {
            *pos = i;
            return 1;
        }
    }
    return 0;
}

static uint8_t scope_auto_measure_half_period(uint8_t idx, uint16_t *half_period) {
    uint16_t first = 0;
    uint16_t opposite = 0;
    uint16_t next = 0;
    uint8_t pp;
    uint8_t level;
    uint8_t falling;

    if (!half_period || idx >= 2u || !scope_ch_enabled[idx]) {
        return 0;
    }
    pp = scope_channel_pp_raw(idx);
    if (pp < 10u) {
        return 0;
    }
    level = scope_channel_mid_raw(idx);
    falling = ui.scope_trigger_edge ? 1u : 0u;
    if (!scope_auto_find_edge(idx, 2u, 2046u, level, falling, &first)) {
        return 0;
    }
    if (!scope_auto_find_edge(idx, (uint16_t)(first + 3u), 2046u, level, (uint8_t)!falling, &opposite)) {
        return 0;
    }
    if (!scope_auto_find_edge(idx, (uint16_t)(first + 3u), 2046u, level, falling, &next) ||
        next <= opposite) {
        return 0;
    }
    *half_period = (uint16_t)(opposite - first);
    return 1;
}

static uint8_t scope_auto_target_channel(void) {
    uint8_t idx = scope_trigger_source_index();

    if (idx < 2u && (scope_auto_time_mask & (uint8_t)(1u << idx)) && scope_ch_enabled[idx]) {
        return idx;
    }
    if ((scope_auto_time_mask & 0x01u) && scope_ch_enabled[0]) {
        return 0;
    }
    if ((scope_auto_time_mask & 0x02u) && scope_ch_enabled[1]) {
        return 1;
    }
    return ui.active_ch == 2u ? 1u : 0u;
}

static uint8_t scope_auto_time_finish(uint8_t final_slow_step) {
    uint8_t changed = 0;

    scope_auto_time_active = 0;
    if (final_slow_step && ui.scope_timebase < SCOPE_AUTO_TIMEBASE_MAX) {
        ++ui.scope_timebase;
        changed = 1;
    }
    if (changed) {
        scope_auto_channel_mask = scope_auto_time_mask;
        scope_auto_channel_steps_left = 8;
        scope_auto_channel_second_pass = 1;
        ui.running = 1;
        scope_h_pos = 0;
        scope_h_value_pos = 0;
        scope_h_value_timebase = scope_safe_timebase();
        scope_cursor_time_sync_screen();
        scope_trigger_locked = 0;
        scope_roll_trigger_reset();
        scope_apply_settings();
        scope_hw_arm();
    } else {
        scope_auto_channel_request(scope_auto_time_mask);
    }
    return changed;
}

uint8_t scope_auto_time_service(void) {
    uint16_t half_period = 0;
    uint8_t idx;
    uint8_t valid;

    if (!scope_auto_time_active || !scope_frame_valid) {
        return 0;
    }
    // A fully clipped DC signal has no edges until the input range is widened.
    uint8_t changed = 0;
    for (uint8_t ch = 0; ch < 2u; ++ch) {
        if ((scope_auto_time_mask & (uint8_t)(1u << ch)) && scope_ch_enabled[ch] &&
            (scope_min_raw[ch] <= SCOPE_AUTO_Y_CLIP_LOW ||
             scope_max_raw[ch] >= SCOPE_AUTO_Y_CLIP_HIGH)) {
            changed |= scope_auto_channel_tune_vdiv(ch);
        }
    }
    if (changed) {
        scope_apply_settings();
        scope_hw_arm();
        return 1;
    }
    idx = scope_auto_target_channel();
    valid = scope_auto_measure_half_period(idx, &half_period);
    if (valid &&
        half_period >= SCOPE_AUTO_HALFPERIOD_MIN &&
        half_period <= SCOPE_AUTO_HALFPERIOD_MAX) {
        return scope_auto_time_finish(1);
    }
    if ((!valid || half_period > SCOPE_AUTO_HALFPERIOD_MAX) &&
        ui.scope_timebase < SCOPE_AUTO_TIMEBASE_MAX &&
        scope_auto_time_steps_left) {
        --scope_auto_time_steps_left;
        ++ui.scope_timebase;
        scope_h_pos = 0;
        scope_h_value_pos = 0;
        scope_h_value_timebase = scope_safe_timebase();
        scope_cursor_time_sync_screen();
        scope_trigger_locked = 0;
        scope_roll_trigger_reset();
        scope_apply_settings();
        scope_hw_arm();
        return 1;
    }
    return scope_auto_time_finish(0);
}

void scope_auto_setup_request(uint8_t mask) {
    mask &= 0x03u;
    if (!mask) {
        mask = (uint8_t)(ui.active_ch == 2u ? 0x02u : 0x01u);
    }
    scope_auto_zero_active = 0;
    scope_auto_channel_mask = 0;
    scope_auto_channel_steps_left = 0;
    scope_auto_channel_second_pass = 0;
    scope_auto_time_mask = mask;
    scope_auto_time_steps_left = SCOPE_AUTO_TIMEBASE_MAX;
    scope_auto_time_active = 1;
    ui.running = 1;
    ui.scope_display = SCOPE_DISPLAY_YT;
    ui.scope_trigger_mode = SCOPE_TRIGGER_AUTO;
    if ((ui.active_ch == 2u && (mask & 0x02u)) ||
        !(mask & 0x01u)) {
        ui.scope_trigger_source = 2u;
    } else {
        ui.scope_trigger_source = 1u;
    }
    ui.scope_trigger_level = 128;
    ui.scope_timebase = 0;
    if ((mask & 0x03u) == 0x03u) {
        scope_ch_pos[0] = scope_clamp_channel_pos(0, 50);
        scope_ch_pos[1] = scope_clamp_channel_pos(1, -50);
    } else {
        if (mask & 0x01u) {
            scope_ch_pos[0] = 0;
        }
        if (mask & 0x02u) {
            scope_ch_pos[1] = 0;
        }
    }
    scope_h_pos = 0;
    scope_h_value_pos = 0;
    scope_h_value_timebase = scope_safe_timebase();
    scope_cursor_time_sync_screen();
    scope_trigger_locked = 0;
    scope_roll_trigger_reset();
    scope_apply_settings();
    scope_hw_arm();
}

static uint8_t scope_auto_channel_tune_vdiv(uint8_t idx) {
    uint8_t pp = scope_channel_pp_raw(idx);
    uint8_t vdiv = scope_vdiv_ch[idx];
    uint8_t next = vdiv;
    uint8_t clipped = (uint8_t)(scope_min_raw[idx] <= SCOPE_AUTO_Y_CLIP_LOW ||
                                scope_max_raw[idx] >= SCOPE_AUTO_Y_CLIP_HIGH);

    if (vdiv >= SCOPE_VDIV_COUNT) {
        vdiv = 3;
        next = vdiv;
    }

    if ((clipped || pp > SCOPE_AUTO_Y_TARGET_MAX) && vdiv + 1u < SCOPE_VDIV_COUNT) {
        next = (uint8_t)(vdiv + 1u);
    } else if (pp >= 8u && pp < SCOPE_AUTO_Y_TARGET_MIN && vdiv > 0u && !clipped) {
        next = (uint8_t)(vdiv - 1u);
    }

    if (next == scope_vdiv_ch[idx]) {
        return 0;
    }
    scope_vdiv_ch[idx] = next;
    if (idx == (ui.active_ch == 2u ? 1u : 0u)) {
        ui.scope_vdiv = scope_safe_vdiv();
        scope_cursor_level_sync_screen();
    }
    return 1;
}

static uint8_t scope_auto_channel_tune(uint8_t idx) {
    uint8_t changed = 0;

    if (idx >= 2u) {
        return 0;
    }
    scope_ch_enabled[idx] = 1;
    changed = scope_auto_channel_tune_vdiv(idx);
    scope_set_channel_pos_from_avg(idx);
    if (idx == scope_trigger_source_index()) {
        ui.scope_trigger_level = scope_channel_mid_raw(idx);
    }
    return changed;
}

void scope_auto_channel_request(uint8_t mask) {
    mask &= 0x03u;
    if (!mask) {
        return;
    }
    ui.running = 1;
    scope_auto_channel_mask = mask;
    scope_auto_channel_steps_left = 8;
    scope_auto_channel_second_pass = 1;
    if (scope_frame_valid) {
        scope_auto_channel_service();
    }
    scope_hw_arm();
}

void scope_auto_channel_service(void) {
    uint8_t changed = 0;

    if (!scope_auto_channel_mask || !scope_frame_valid) {
        return;
    }
    if (scope_auto_channel_mask & 0x01u) {
        changed = (uint8_t)(changed | scope_auto_channel_tune(0));
    }
    if (scope_auto_channel_mask & 0x02u) {
        changed = (uint8_t)(changed | scope_auto_channel_tune(1));
    }
    scope_trace_invalidate();
    if (changed && scope_auto_channel_steps_left) {
        --scope_auto_channel_steps_left;
        scope_apply_settings();
        scope_hw_arm();
        return;
    }
    if (scope_auto_channel_second_pass) {
        scope_auto_channel_second_pass = 0;
        scope_auto_channel_steps_left = 3;
        scope_apply_settings();
        scope_hw_arm();
        return;
    }
    if (scope_auto_channel_mask & (uint8_t)(1u << scope_trigger_source_index())) {
        ui.scope_trigger_level = scope_channel_mid_raw(scope_trigger_source_index());
    }
    scope_auto_channel_mask = 0;
    scope_auto_channel_steps_left = 0;
}

static void scope_set_channel_pos_from_avg(uint8_t idx) {
    int16_t delta = (int16_t)scope_avg_raw[idx] - 128;
    int16_t pos = (int16_t)((delta * 7 + (delta >= 0 ? 6 : -6)) / 12);

    scope_ch_pos[idx] = scope_clamp_channel_pos(idx, pos);
}

void scope_adjust_selected_param(int8_t dir) {
    scope_sanitize_state();

    if (ui.scope_param == SCOPE_PARAM_VIEW) {
        scope_cycle_display(dir);
    } else if (ui.scope_param == SCOPE_PARAM_ENABLE) {
        scope_toggle_active_channel_enabled();
    } else if (ui.scope_param == SCOPE_PARAM_PROBE) {
        scope_toggle_active_channel_probe();
    } else if (ui.scope_param == SCOPE_PARAM_GAIN) {
        scope_cycle_active_channel_vdiv(dir);
    } else if (ui.scope_param == SCOPE_PARAM_COUPLING) {
        scope_toggle_active_channel_coupling();
    } else if (ui.scope_param == SCOPE_PARAM_ZERO) {
        scope_adjust_active_channel_zero(dir);
    } else if (ui.scope_param == SCOPE_PARAM_POSITION) {
        scope_adjust_active_channel_pos(dir);
    } else if (ui.scope_param == SCOPE_PARAM_TIME) {
        scope_step_timebase(dir);
    } else if (ui.scope_param == SCOPE_PARAM_TRIGGER) {
        scope_cycle_trigger_mode(dir);
    } else if (ui.scope_param == SCOPE_PARAM_TRIG_SOURCE) {
        scope_cycle_trigger_source(dir);
    } else if (ui.scope_param == SCOPE_PARAM_TRIG_LEVEL) {
        scope_adjust_trigger_level(dir);
    } else if (ui.scope_param == SCOPE_PARAM_TRIG_TYPE) {
        scope_cycle_trigger_mode(dir);
    } else if (ui.scope_param == SCOPE_PARAM_TRIG_EDGE) {
        scope_toggle_trigger_edge();
    } else if (ui.scope_param == SCOPE_PARAM_MEASURE) {
        scope_step_measure_param(dir);
    } else if (ui.scope_cursor_mode == SCOPE_CURSOR_LEVEL) {
        scope_adjust_cursor(dir);
    } else {
        cycle_u8(&ui.scope_cursor_mode, SCOPE_CURSOR_COUNT, dir);
    }
}

void scope_select_or_advance_param(uint8_t param) {
    if (param >= SCOPE_PARAM_COUNT) {
        param = SCOPE_PARAM_POSITION;
    }
    if (ui.scope_channel_menu && !scope_param_is_channel(param)) {
        ui.scope_channel_menu = 0;
    }
    if (ui.scope_trigger_menu && !scope_param_is_trigger(param)) {
        ui.scope_trigger_menu = 0;
    }
    if (ui.scope_param == param) {
        if (param == SCOPE_PARAM_CURSOR) {
            scope_cycle_cursor();
        } else if (param == SCOPE_PARAM_TRIGGER) {
            scope_open_trigger_menu(SCOPE_PARAM_TRIG_TYPE);
        } else if (param == SCOPE_PARAM_ENABLE) {
            scope_toggle_active_channel_enabled();
        } else if (param == SCOPE_PARAM_PROBE) {
            scope_toggle_active_channel_probe();
        } else if (param == SCOPE_PARAM_GAIN) {
            scope_cycle_active_channel_vdiv(1);
        } else if (param == SCOPE_PARAM_COUPLING) {
            scope_toggle_active_channel_coupling();
        } else if (param == SCOPE_PARAM_ZERO) {
            scope_adjust_active_channel_zero(1);
        } else if (param == SCOPE_PARAM_POSITION) {
            scope_adjust_active_channel_pos(1);
        } else if (param == SCOPE_PARAM_TIME) {
            scope_step_timebase(1);
        } else if (param == SCOPE_PARAM_TRIG_SOURCE) {
            scope_cycle_trigger_source(1);
        } else if (param == SCOPE_PARAM_TRIG_LEVEL) {
            scope_adjust_trigger_level(1);
        } else if (param == SCOPE_PARAM_TRIG_TYPE) {
            scope_cycle_trigger_mode(1);
        } else if (param == SCOPE_PARAM_TRIG_EDGE) {
            scope_toggle_trigger_edge();
        } else if (param == SCOPE_PARAM_MEASURE) {
            if (ui.scope_measure_menu) {
                scope_step_measure_param(1);
            } else {
                scope_open_measure_menu();
            }
        } else {
            scope_adjust_selected_param(1);
        }
    } else {
        ui.scope_param = param;
    }
}

uint8_t scope_play_menu_value(void) {
    if (ui.mode != UI_MODE_SCOPE) {
        return 0;
    }
    if (ui.scope_move_mode) {
        if (ui.scope_move_sel == SCOPE_MOVE_SEL_CHANNEL) {
            scope_cycle_move_channel();
        } else if (ui.scope_move_sel == SCOPE_MOVE_SEL_ZERO) {
            scope_reset_move_positions();
        }
        scope_transient_menu_touch();
        return 1;
    }
    if (ui.scope_measure_menu) {
        scope_activate_measure_menu_item();
        scope_transient_menu_touch();
        return 1;
    }
    if (ui.scope_cursor_menu) {
        if (ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_MODE) {
            scope_cycle_cursor();
        } else {
            ui.scope_cursor_sel ^= 1u;
            ui.scope_cursor_menu_sel = ui.scope_cursor_sel ?
                SCOPE_CURSOR_MENU_SECOND :
                SCOPE_CURSOR_MENU_FIRST;
        }
        scope_transient_menu_touch();
        return 1;
    }
    if (ui.scope_channel_menu || ui.scope_trigger_menu) {
        if (ui.scope_param == SCOPE_PARAM_GAIN) {
            scope_cycle_active_channel_vdiv(1);
            scope_transient_menu_touch();
            return 1;
        }
        if (ui.scope_param == SCOPE_PARAM_TIME) {
            scope_transient_menu_touch();
            return 1;
        }
        scope_select_or_advance_param(ui.scope_param);
        scope_transient_menu_touch();
        return 1;
    }
    return 0;
}

void scope_channel_key(uint8_t channel) {
    uint8_t idx;

    if (channel < 1u || channel > 2u) {
        channel = 1;
    }
    idx = (uint8_t)(channel - 1u);
    if (ui.scope_channel_menu && ui.active_ch == channel) {
        ui.scope_channel_menu = 0;
        ui.softkeys_ms = 0;
        ui.scope_move_menu_ms = 0;
        return;
    }
    ui.active_ch = channel;
    ui.scope_cursor_sel = idx;
    scope_cursor_level_sync_screen();
    scope_clear_menus();
    ui.scope_channel_menu = 1;
    scope_transient_menu_touch();
    ui.scope_param = SCOPE_PARAM_GAIN;
    softkeys_flash_for(SCOPE_CHANNEL_MENU_MS);
}

// ---------------------------------------------------------------------------
// Keys on the oscilloscope screen (dispatched by ui_keys.c).
//
// One rule for every menu: F1..F4 act on the chip drawn above them (the first
// press selects it, a second press changes it), up/down change the selected
// chip, left/right move between chips, MENU or the menu timeout closes it.
// Without a menu F1..F4 open MOVE / CURSOR / TRIGGER / MEASURE, CH1/CH2 the
// channel menu, up/down change V/div of the active channel and left/right
// the time base.
// ---------------------------------------------------------------------------

static void scope_on_f1(void) {
    if (ui.scope_cursor_menu) {
        softkeys_flash();   // DELTA above F1 is a readout
    } else if (ui.scope_measure_menu) {
        scope_select_or_activate_measure_item(SCOPE_MEASURE_MENU_CH1);
    } else if (ui.scope_move_mode) {
        scope_move_key_in_menu();
    } else if (ui.scope_channel_menu) {
        scope_select_or_advance_param(SCOPE_PARAM_ENABLE);
    } else if (ui.scope_trigger_menu) {
        scope_select_or_advance_param(SCOPE_PARAM_TRIG_SOURCE);
    } else {
        scope_open_move_mode();
    }
}

static void scope_on_f2(void) {
    if (ui.scope_measure_menu) {
        scope_select_or_activate_measure_item(SCOPE_MEASURE_MENU_VALUE);
    } else if (ui.scope_move_mode) {
        ui.scope_move_sel = SCOPE_MOVE_SEL_Y;
    } else if (ui.scope_channel_menu) {
        scope_select_or_advance_param(SCOPE_PARAM_PROBE);
    } else if (ui.scope_trigger_menu) {
        scope_select_or_advance_param(SCOPE_PARAM_TRIG_EDGE);
    } else if (ui.scope_cursor_menu) {
        scope_select_cursor_menu_item(SCOPE_CURSOR_MENU_MODE);
    } else {
        scope_open_cursor_menu();
    }
}

static void scope_on_f3(void) {
    if (ui.scope_move_mode) {
        ui.scope_move_sel = SCOPE_MOVE_SEL_X;
    } else if (ui.scope_cursor_menu) {
        scope_select_cursor_menu_item(SCOPE_CURSOR_MENU_FIRST);
    } else if (ui.scope_measure_menu) {
        scope_select_or_activate_measure_item(SCOPE_MEASURE_MENU_CH2);
    } else if (ui.scope_channel_menu) {
        scope_select_or_advance_param(SCOPE_PARAM_COUPLING);
    } else if (ui.scope_trigger_menu) {
        scope_select_or_advance_param(SCOPE_PARAM_TRIG_TYPE);
    } else {
        scope_open_trigger_menu(SCOPE_PARAM_TRIG_TYPE);
    }
}

static void scope_on_f4(void) {
    if (ui.scope_move_mode) {
        scope_select_or_reset_move_zero();
    } else if (ui.scope_measure_menu) {
        scope_select_or_activate_measure_item(SCOPE_MEASURE_MENU_VISIBLE);
    } else if (ui.scope_cursor_menu) {
        scope_select_cursor_menu_item(SCOPE_CURSOR_MENU_SECOND);
    } else if (ui.scope_channel_menu) {
        scope_select_or_advance_param(SCOPE_PARAM_GAIN);
    } else if (ui.scope_trigger_menu) {
        scope_select_or_advance_param(SCOPE_PARAM_TRIG_LEVEL);
    } else {
        scope_open_measure_menu();
    }
}

void scope_on_softkey(uint8_t index) {
    static void (*const keys[4])(void) = {scope_on_f1, scope_on_f2, scope_on_f3, scope_on_f4};
    keys[index & 3u]();
    ui_render_local_change();
}

// OK plays the selected menu value, else starts / stops the capture.
void scope_on_ok(void) {
    if (scope_play_menu_value()) {
        ui_render_local_change();
    } else if (ui.scope_move_mode) {
        scope_select_or_reset_move_zero();
        ui_render_local_change();
    } else {
        ui.running ^= 1u;
        if (ui.running) {
            scope_hw_arm();
        }
        ui_render_mode_content();
    }
}

// AUTO: zero on the zero parameter, trigger level to mid-signal in the
// trigger menu, channel auto-range in the channel menu, else auto-setup.
void scope_on_auto(void) {
    uint8_t active = (uint8_t)(ui.active_ch == 2u ? 0x02u : 0x01u);
    if (ui.scope_param == SCOPE_PARAM_ZERO) {
        scope_auto_zero_begin(active);
    } else if (ui.scope_trigger_menu) {
        if (scope_frame_valid) {
            ui.scope_trigger_level = scope_channel_mid_raw(scope_trigger_source_index());
        }
    } else if (ui.scope_channel_menu) {
        scope_auto_channel_request(active);
    } else {
        uint8_t mask = (uint8_t)((scope_ch_enabled[0] ? 0x01u : 0u) | (scope_ch_enabled[1] ? 0x02u : 0u));
        scope_auto_setup_request(mask ? mask : active);
    }
    ui_render_local_change();
}

// SAVE toggles the afterglow (persistence) display.
void scope_on_save(void) {
    ui.scope_afterglow ^= 1u;
    if (!ui.scope_afterglow) {
        scope_after_valid[0] = 0;
        scope_after_valid[1] = 0;
    }
    ui_render_local_change();
}

void scope_on_channel(uint8_t ch) {
    scope_channel_key(ch);
    ui_render_local_change();
}

void scope_on_adjust(int8_t dir, uint8_t repeat) {
    (void)repeat;
    if (scope_any_menu_open()) {
        scope_adjust_selected_param(dir);
    } else {
        scope_cycle_active_channel_vdiv((int8_t)-dir);   // same direction as in the channel menu
    }
}

// MENU with a scope menu open closes it (the mode menu needs a second press).
uint8_t scope_close_open_menu(void) {
    if (!scope_any_menu_open()) {
        return 0;
    }
    scope_clear_menus();
    ui.scope_move_menu_ms = 0;
    ui.scope_move_sel = SCOPE_MOVE_SEL_CHANNEL;
    ui.softkeys_ms = 0;
    ui.chrome_visible = 0;
    return 1;
}
