// Oscilloscope engine: capture, triggering, roll modes, measurements.
#include "ui_internal.h"

static uint16_t scope_range_code_for_channel(uint8_t idx);
static uint32_t scope_estimate_freq_hz_window(uint8_t idx, uint16_t start, uint16_t end, uint8_t min_raw, uint8_t max_raw);
uint16_t scope_frame_age_ms;
uint16_t scope_frame_measured_ms;   // between the last two captured frames
uint8_t scope_samples[SCOPE_SAMPLE_BYTES] __attribute__((aligned(4)));
static uint8_t scope_capture_samples[SCOPE_SAMPLE_BYTES] __attribute__((aligned(4)));
uint8_t scope_frame_valid;
uint16_t scope_frame_id;
uint8_t scope_min_raw[2];
uint8_t scope_max_raw[2];
uint8_t scope_avg_raw[2];
static uint32_t scope_sq_sum_raw[2];
static int32_t scope_mean_mv[2];
static uint8_t scope_measure_min_hist[2][SCOPE_MEASURE_WINDOW];
static uint8_t scope_measure_max_hist[2][SCOPE_MEASURE_WINDOW];
static uint16_t scope_measure_rms_hist[2][SCOPE_MEASURE_WINDOW];
static uint32_t scope_measure_freq_hist[2][SCOPE_MEASURE_WINDOW];
static int32_t scope_measure_mean_hist[2][SCOPE_MEASURE_WINDOW];
static uint8_t scope_measure_hist_pos;
static uint8_t scope_measure_hist_ready;
uint8_t scope_ch_enabled[2] = {1, 1};
uint8_t scope_probe_x10[2];
uint8_t scope_vdiv_ch[2];
uint8_t scope_coupling_dc[2] = {1, 1};
int16_t scope_zero_offset[2];
uint8_t scope_auto_zero_active;
uint8_t scope_auto_zero_mask;
uint8_t scope_auto_zero_stable_count;
uint8_t scope_auto_zero_steps_left;
uint8_t scope_auto_time_active;
uint8_t scope_auto_time_mask;
uint8_t scope_auto_time_steps_left;
uint8_t scope_auto_channel_mask;
uint8_t scope_auto_channel_steps_left;
uint8_t scope_auto_channel_second_pass;
uint8_t scope_cursor_x[2] = {80, 176};
uint8_t scope_cursor_y[2] = {86, 170};
int16_t scope_cursor_time_value[2] = {-48, 48};
uint8_t scope_cursor_timebase[2] = {SCOPE_TIMEBASE_DEFAULT, SCOPE_TIMEBASE_DEFAULT};
int32_t scope_cursor_level_mv[2] = {263, -263};
int8_t scope_ch_pos[2];
int8_t scope_h_pos;
int8_t scope_h_value_pos;
uint8_t scope_h_value_timebase;
uint8_t scope_measure_param;
uint8_t scope_measure_mask[2] = {1u, 1u};
uint8_t scope_measure_visible = 1;
uint16_t scope_roll_offset;
static uint8_t scope_slow_roll_raw[2][SCOPE_SLOW_ROLL_MAX_POINTS];
uint16_t scope_slow_roll_count;
static uint16_t scope_slow_roll_head;
static uint8_t scope_slow_roll_timebase = 0xFFu;
static uint16_t scope_slow_roll_seq = 0xFFFFu;
uint16_t scope_trigger_offset;
uint8_t scope_trigger_locked;
static uint8_t scope_roll_trigger_pending;
static uint16_t scope_roll_trigger_seq;
static uint16_t scope_roll_trigger_target_seq;
int16_t scope_roll_display_offset;
int16_t scope_after_y[2][SCOPE_TRACE_MAX_POINTS];
uint8_t scope_after_count[2];
uint8_t scope_after_valid[2];
uint8_t scope_hide_traces = 0; // 0=NONE, 1=CH1, 2=CH2, 3=ALL
static const uint16_t scope_vdiv_range_code[] = {1000u, 400u, 200u, 100u, 40u, 20u, 10u, 4u, 2u};
static const char *const scope_display_short[] = {"YT", "ROLL", "XY"};

uint8_t scope_safe_display(void) {
    return ui.scope_display < SCOPE_DISPLAY_COUNT ? ui.scope_display : SCOPE_DISPLAY_YT;
}

uint8_t scope_safe_cursor(void) {
    return ui.scope_cursor_mode < SCOPE_CURSOR_COUNT ? ui.scope_cursor_mode : SCOPE_CURSOR_OFF;
}

uint8_t scope_safe_timebase(void) {
    return ui.scope_timebase < SCOPE_TIMEBASE_COUNT ? ui.scope_timebase : SCOPE_TIMEBASE_DEFAULT;
}

uint8_t scope_slow_roll_active(void) {
    return ui.scope_display == SCOPE_DISPLAY_YT &&
           scope_safe_timebase() >= SCOPE_SLOW_ROLL_TIMEBASE_START;
}

static uint8_t scope_soft_roll_active(void) {
    return ui.scope_display == SCOPE_DISPLAY_YT &&
           scope_safe_timebase() == SCOPE_SOFT_ROLL_TIMEBASE;
}

static uint8_t scope_irq_roll_active(void) {
    return ui.scope_display == SCOPE_DISPLAY_YT &&
           scope_safe_timebase() >= SCOPE_IRQ_ROLL_TIMEBASE_START;
}

static void scope_slow_roll_reset(void) {
    scope_slow_roll_count = 0;
    scope_slow_roll_head = 0;
    scope_slow_roll_timebase = scope_safe_timebase();
    scope_slow_roll_seq = 0xFFFFu;
    scope_roll_trigger_pending = 0;
    scope_roll_trigger_seq = 0;
    scope_roll_trigger_target_seq = 0;
    scope_roll_display_offset = 0;
    for (uint16_t i = 0; i < SCOPE_SLOW_ROLL_MAX_POINTS; ++i) {
        scope_slow_roll_raw[0][i] = 128;
        scope_slow_roll_raw[1][i] = 128;
    }
}

static uint16_t scope_slow_roll_physical_index(uint16_t logical_index) {
    uint16_t index;

    if (scope_slow_roll_count < SCOPE_SLOW_ROLL_MAX_POINTS) {
        return logical_index;
    }
    index = (uint16_t)(scope_slow_roll_head + logical_index);
    return index >= SCOPE_SLOW_ROLL_MAX_POINTS ?
        (uint16_t)(index - SCOPE_SLOW_ROLL_MAX_POINTS) : index;
}

uint8_t scope_slow_roll_raw_at(uint8_t ch, uint16_t logical_index) {
    return scope_slow_roll_raw[ch][scope_slow_roll_physical_index(logical_index)];
}

void scope_roll_trigger_reset(void) {
    scope_roll_trigger_pending = 0;
    scope_roll_trigger_seq = 0;
    scope_roll_trigger_target_seq = 0;
    scope_roll_display_offset = 0;
}

uint8_t scope_safe_vdiv(void) {
    uint8_t idx = ui.active_ch == 2u ? 1u : 0u;

    return scope_vdiv_ch[idx] < SCOPE_VDIV_COUNT ? scope_vdiv_ch[idx] : 0u;
}

uint8_t scope_channel_range_index(uint8_t idx) {
    if (idx >= SETTINGS_SCOPE_CHANNEL_COUNT) {
        idx = 0;
    }
    return scope_vdiv_ch[idx] < SETTINGS_SCOPE_RANGE_COUNT ? scope_vdiv_ch[idx] : 0u;
}

uint16_t scope_bias_dac_for_channel(uint8_t idx) {
    uint8_t range = scope_channel_range_index(idx);
    int32_t dac = (int32_t)ui_settings.scope_bias[idx][range] +
                  ((int32_t)ui_settings.scope_bias_rate[idx][range] * scope_zero_offset[idx]) / 100;

    if (dac < 0) {
        return 0;
    }
    if (dac > 4095) {
        return 4095;
    }
    return (uint16_t)dac;
}

static uint8_t scope_param_in_order(const uint8_t *order, uint8_t count, uint8_t param) {
    for (uint8_t i = 0; i < count; ++i) {
        if (order[i] == param) {
            return 1;
        }
    }
    return 0;
}

uint8_t scope_param_is_channel(uint8_t param) {
    return scope_param_in_order(scope_channel_param_order,
                                (uint8_t)sizeof(scope_channel_param_order),
                                param);
}

uint8_t scope_param_is_trigger(uint8_t param) {
    return scope_param_in_order(scope_trigger_param_order,
                                (uint8_t)sizeof(scope_trigger_param_order),
                                param);
}

static uint8_t scope_param_is_global(uint8_t param) {
    return scope_param_in_order(scope_global_param_order,
                                (uint8_t)sizeof(scope_global_param_order),
                                param);
}

uint8_t scope_measure_bit(uint8_t measure) {
    if (measure >= SCOPE_MEASURE_COUNT) {
        measure = SCOPE_MEASURE_VPP;
    }
    return (uint8_t)(1u << measure);
}

uint8_t scope_measure_valid_mask(void) {
    return (uint8_t)((1u << SCOPE_MEASURE_COUNT) - 1u);
}

uint8_t scope_measure_enabled_for(uint8_t idx, uint8_t measure) {
    if (idx >= 2u) {
        idx = 0;
    }
    return (scope_measure_mask[idx] & scope_measure_bit(measure)) ? 1u : 0u;
}

uint8_t scope_trigger_source_index(void) {
    return ui.scope_trigger_source == 2u ? 1u : 0u;
}

void scope_sanitize_state(void) {
    ui.scope_display = scope_safe_display();
    ui.scope_cursor_mode = scope_safe_cursor();
    ui.scope_timebase = scope_safe_timebase();
    if (ui.scope_cursor_sel > 1u) {
        ui.scope_cursor_sel = 0;
    }
    if (ui.scope_param >= SCOPE_PARAM_COUNT) {
        ui.scope_param = SCOPE_PARAM_POSITION;
    }
    ui.scope_channel_menu = ui.scope_channel_menu ? 1u : 0u;
    ui.scope_trigger_menu = ui.scope_trigger_menu ? 1u : 0u;
    ui.scope_measure_menu = ui.scope_measure_menu ? 1u : 0u;
    ui.scope_cursor_menu = ui.scope_cursor_menu ? 1u : 0u;
    if (ui.scope_cursor_menu_sel < SCOPE_CURSOR_MENU_MODE ||
        ui.scope_cursor_menu_sel > SCOPE_CURSOR_MENU_SECOND) {
        ui.scope_cursor_menu_sel = SCOPE_CURSOR_MENU_MODE;
    }
    ui.scope_move_mode = ui.scope_move_mode ? 1u : 0u;
    if (ui.scope_move_sel > SCOPE_MOVE_SEL_ZERO) {
        ui.scope_move_sel = SCOPE_MOVE_SEL_CHANNEL;
    }
    if (ui.scope_channel_menu) {
        ui.scope_trigger_menu = 0;
        ui.scope_measure_menu = 0;
        ui.scope_cursor_menu = 0;
        ui.scope_move_mode = 0;
        if (!scope_param_is_channel(ui.scope_param)) {
            ui.scope_param = SCOPE_PARAM_ENABLE;
        }
    } else if (ui.scope_trigger_menu) {
        ui.scope_measure_menu = 0;
        ui.scope_cursor_menu = 0;
        ui.scope_move_mode = 0;
        if (!scope_param_is_trigger(ui.scope_param)) {
            ui.scope_param = SCOPE_PARAM_TRIG_TYPE;
        }
    } else if (ui.scope_measure_menu) {
        ui.scope_cursor_menu = 0;
        ui.scope_move_mode = 0;
        ui.scope_param = SCOPE_PARAM_MEASURE;
        if (ui.scope_measure_menu_sel >= SCOPE_MEASURE_MENU_COUNT) {
            ui.scope_measure_menu_sel = SCOPE_MEASURE_MENU_VALUE;
        }
    } else if (ui.scope_cursor_menu) {
        ui.scope_move_mode = 0;
        ui.scope_param = SCOPE_PARAM_CURSOR;
    } else if (!scope_param_is_global(ui.scope_param)) {
        ui.scope_param = SCOPE_PARAM_POSITION;
    }
    if (!scope_any_menu_open()) {
        ui.scope_move_menu_ms = 0;
    }
    if (ui.scope_trigger_source < 1u || ui.scope_trigger_source > 2u) {
        ui.scope_trigger_source = 1;
    }
    if (ui.scope_trigger_mode >= SCOPE_TRIGGER_COUNT) {
        ui.scope_trigger_mode = SCOPE_TRIGGER_AUTO;
    }
    if (scope_measure_param >= SCOPE_MEASURE_COUNT) {
        scope_measure_param = SCOPE_MEASURE_VPP;
    }
    if (scope_hide_traces >= 4u ||
        (scope_hide_traces == 3u && !scope_math_mode && !scope_fft_src)) {
        scope_hide_traces = 0u;
    }
    scope_measure_mask[0] &= scope_measure_valid_mask();
    scope_measure_mask[1] &= scope_measure_valid_mask();
    if (ui.scope_trigger_level < 12u) {
        ui.scope_trigger_level = 12;
    } else if (ui.scope_trigger_level > 243u) {
        ui.scope_trigger_level = 243;
    }
    ui.scope_trigger_edge = ui.scope_trigger_edge ? 1u : 0u;
    if (ui.active_ch < 1u || ui.active_ch > 2u) {
        ui.active_ch = 1;
    }
    for (uint8_t i = 0; i < 2u; ++i) {
        scope_ch_enabled[i] = scope_ch_enabled[i] ? 1u : 0u;
        scope_probe_x10[i] = scope_probe_x10[i] ? 1u : 0u;
        if (scope_vdiv_ch[i] >= SCOPE_VDIV_COUNT) {
            scope_vdiv_ch[i] = 0;
        }
        if (scope_cursor_time_value[i] < -128) {
            scope_cursor_time_value[i] = -128;
        } else if (scope_cursor_time_value[i] > 127) {
            scope_cursor_time_value[i] = 127;
        }
        if (scope_cursor_timebase[i] >= SCOPE_TIMEBASE_COUNT) {
            scope_cursor_timebase[i] = scope_safe_timebase();
        }
        scope_coupling_dc[i] = scope_coupling_dc[i] ? 1u : 0u;
        if (scope_zero_offset[i] < -100) {
            scope_zero_offset[i] = -100;
        } else if (scope_zero_offset[i] > 100) {
            scope_zero_offset[i] = 100;
        }
    }
    ui.scope_vdiv = scope_safe_vdiv();
    for (uint8_t i = 0; i < 2u; ++i) {
        scope_ch_pos[i] = scope_clamp_channel_pos(i, scope_ch_pos[i]);
    }
    if (scope_h_pos < -SCOPE_H_POS_LIMIT) {
        scope_h_pos = -SCOPE_H_POS_LIMIT;
    } else if (scope_h_pos > SCOPE_H_POS_LIMIT) {
        scope_h_pos = SCOPE_H_POS_LIMIT;
    }
    if (scope_h_value_pos < -SCOPE_H_POS_LIMIT) {
        scope_h_value_pos = -SCOPE_H_POS_LIMIT;
    } else if (scope_h_value_pos > SCOPE_H_POS_LIMIT) {
        scope_h_value_pos = SCOPE_H_POS_LIMIT;
    }
    if (scope_h_value_timebase >= SCOPE_TIMEBASE_COUNT) {
        scope_h_value_timebase = scope_safe_timebase();
    }
}

const char *scope_param_value(uint8_t param) {
    if (param == SCOPE_PARAM_ENABLE) {
        return scope_channel_enable_label();
    }
    if (param == SCOPE_PARAM_PROBE) {
        return scope_probe_label();
    }
    if (param == SCOPE_PARAM_GAIN) {
        return scope_vdiv_chip_label();
    }
    if (param == SCOPE_PARAM_COUPLING) {
        return scope_coupling_label();
    }
    if (param == SCOPE_PARAM_ZERO) {
        return scope_zero_label();
    }
    if (param == SCOPE_PARAM_POSITION) {
        return scope_position_label();
    }
    if (param == SCOPE_PARAM_TIME) {
        return scope_timebase_chip_label();
    }
    if (param == SCOPE_PARAM_TRIGGER) {
        return scope_trigger_chip_label();
    }
    if (param == SCOPE_PARAM_CURSOR) {
        return scope_cursor_chip_label();
    }
    if (param == SCOPE_PARAM_TRIG_SOURCE) {
        return scope_trigger_source_label();
    }
    if (param == SCOPE_PARAM_TRIG_LEVEL) {
        return scope_trigger_level_label();
    }
    if (param == SCOPE_PARAM_TRIG_TYPE) {
        return scope_trigger_chip_label();
    }
    if (param == SCOPE_PARAM_TRIG_EDGE) {
        return scope_trigger_edge_label();
    }
    if (param == SCOPE_PARAM_MEASURE) {
        return scope_measure_chip_label();
    }
    return scope_display_short[scope_safe_display()];
}

uint16_t scope_menu_accent(void) {
    if (ui.scope_channel_menu) {
        return scope_channel_color(ui.active_ch);
    }
    if (ui.scope_trigger_menu) {
        return scope_channel_color(ui.scope_trigger_source);
    }
    return C_SCOPE;
}

uint16_t scope_visible_sample_count(void) {
    uint8_t timebase = scope_safe_timebase();

    if (timebase <= SCOPE_FAST_HW_TIMEBASE_MAX) {
        uint32_t screen_ns = scope_timebase_unit_ns[timebase] * SCOPE_X_DIVS * 10u;
        uint32_t count = (screen_ns + SCOPE_FAST_HW_SAMPLE_NS / 2u) / SCOPE_FAST_HW_SAMPLE_NS;
        if (count < 2u) {
            count = 2u;
        }
        if (count > SCOPE_VISIBLE_SAMPLE_COUNT) {
            count = SCOPE_VISIBLE_SAMPLE_COUNT;
        }
        return (uint16_t)count;
    }
    return SCOPE_VISIBLE_SAMPLE_COUNT;
}

static int32_t scope_h_pos_sample_offset(void) {
    uint16_t visible_samples = scope_visible_sample_count();
    int32_t numerator = (int32_t)scope_h_pos * (int32_t)(visible_samples / 2u);

    if (numerator >= 0) {
        numerator += SCOPE_H_POS_LIMIT / 2;
    } else {
        numerator -= SCOPE_H_POS_LIMIT / 2;
    }
    return numerator / SCOPE_H_POS_LIMIT;
}

uint16_t scope_capture_window_start(void) {
    uint16_t max_start = (uint16_t)(SCOPE_SAMPLE_COUNT - scope_visible_sample_count());
    int32_t start = scope_trigger_locked ? (int32_t)scope_trigger_offset :
        (int32_t)(max_start / 2u) + scope_h_pos_sample_offset();

    // Capture boundaries are not adjacent in time; never wrap a display window.
    if (start < 0) {
        return 0;
    }
    if (start > max_start) {
        return max_start;
    }
    return (uint16_t)start;
}

static uint16_t scope_trigger_screen_sample_pos(void) {
    uint16_t visible_samples = scope_visible_sample_count();
    int32_t pos = (int32_t)(visible_samples / 2u) + scope_h_pos_sample_offset();

    if (pos < 0) {
        return 0;
    }
    if (pos >= (int32_t)visible_samples) {
        return (uint16_t)(visible_samples - 1u);
    }
    return (uint16_t)pos;
}

uint8_t scope_append_text(char *out, uint8_t pos, uint8_t max_len, const char *text) {
    while (*text && pos < (uint8_t)(max_len - 1u)) {
        out[pos++] = *text++;
    }
    out[pos] = 0;
    return pos;
}

uint16_t scope_visible_grid_height(void) {
    return ui.chrome_visible ? 124u : 190u;
}

static int16_t scope_visible_grid_top_y(void) {
    return ui.chrome_visible ? 55 : 28;
}

int16_t scope_visible_grid_mid_y(void) {
    return (int16_t)(scope_visible_grid_top_y() + scope_visible_grid_height() / 2u);
}

int16_t scope_channel_base_center_for(uint8_t idx) {
    if (ui.chrome_visible) {
        return idx ? 111 : 91;
    }
    return idx ? (int16_t)(28 + 190 / 2 + 28) : (int16_t)(28 + 190 / 2 - 28);
}

int8_t scope_clamp_channel_pos(uint8_t idx, int16_t pos) {
    int16_t base = scope_channel_base_center_for(idx >= 2u ? 0u : idx);
    int16_t min_pos = (int16_t)(scope_visible_grid_top_y() - base);
    int16_t max_pos = (int16_t)(scope_visible_grid_top_y() +
                                (int16_t)scope_visible_grid_height() - 1 -
                                base);

    if (min_pos < -SCOPE_V_POS_LIMIT) {
        min_pos = -SCOPE_V_POS_LIMIT;
    }
    if (max_pos > SCOPE_V_POS_LIMIT) {
        max_pos = SCOPE_V_POS_LIMIT;
    }
    if (pos < min_pos) {
        pos = min_pos;
    } else if (pos > max_pos) {
        pos = max_pos;
    }
    return (int8_t)pos;
}

int32_t scope_signed_round_div(int32_t value, int32_t divisor) {
    if (value >= 0) {
        return (value + divisor / 2) / divisor;
    }
    return (value - divisor / 2) / divisor;
}

static int16_t scope_rescale_cursor_value_for_timebase(int16_t value,
                                                       uint32_t old_unit_ns,
                                                       uint32_t new_unit_ns) {
    enum {
        LIMIT = 127,
    };
    uint8_t negative = 0;
    uint16_t mag;
    uint32_t whole;
    uint32_t rem_step;
    uint32_t rem = 0;

    if (!value || !old_unit_ns || !new_unit_ns) {
        return 0;
    }
    if (value < 0) {
        negative = 1;
        mag = (uint16_t)(-value);
    } else {
        mag = (uint16_t)value;
    }
    whole = old_unit_ns / new_unit_ns;
    rem_step = old_unit_ns % new_unit_ns;
    if (whole > (uint32_t)LIMIT / mag) {
        return negative ? (int16_t)-LIMIT : (int16_t)LIMIT;
    }
    whole *= mag;
    for (uint16_t i = 0; i < mag; ++i) {
        rem += rem_step;
        if (rem >= new_unit_ns) {
            rem -= new_unit_ns;
            ++whole;
            if (whole >= LIMIT) {
                return negative ? (int16_t)-LIMIT : (int16_t)LIMIT;
            }
        }
    }
    if (rem >= (new_unit_ns + 1u) / 2u) {
        ++whole;
    }
    if (whole > LIMIT) {
        whole = LIMIT;
    }
    return negative ? (int16_t)-(int16_t)whole : (int16_t)whole;
}

static uint8_t scope_cursor_x_from_value(uint8_t idx) {
    uint8_t timebase;
    int16_t pos;
    int16_t raw;

    idx = idx ? 1u : 0u;
    timebase = scope_cursor_timebase[idx] < SCOPE_TIMEBASE_COUNT ?
        scope_cursor_timebase[idx] :
        scope_safe_timebase();
    pos = scope_rescale_cursor_value_for_timebase(scope_cursor_time_value[idx],
                                                  scope_timebase_unit_ns[timebase],
                                                  scope_timebase_unit_ns[scope_safe_timebase()]);
    raw = (int16_t)(128 + pos);
    if (raw < 0) {
        raw = 0;
    } else if (raw > 255) {
        raw = 255;
    }
    return (uint8_t)raw;
}

void scope_cursor_time_sync_screen(void) {
    for (uint8_t i = 0; i < 2u; ++i) {
        scope_cursor_x[i] = scope_cursor_x_from_value(i);
    }
}

void scope_cursor_store_time_from_raw(uint8_t idx) {
    idx = idx ? 1u : 0u;
    scope_cursor_time_value[idx] = (int16_t)scope_cursor_x[idx] - 128;
    scope_cursor_timebase[idx] = scope_safe_timebase();
}

static int32_t scope_cursor_level_mv_from_raw(uint8_t raw) {
    return scope_signed_round_div(((int32_t)128 - (int32_t)raw) *
                                      (int32_t)scope_vdiv_mv() *
                                      (int32_t)SCOPE_Y_DIVS,
                                  255);
}

static uint8_t scope_cursor_y_from_level_mv(int32_t mv) {
    int32_t full_scale = (int32_t)scope_vdiv_mv() * (int32_t)SCOPE_Y_DIVS;
    int32_t raw_delta;
    int32_t raw;

    if (full_scale <= 0) {
        return 128;
    }
    raw_delta = scope_signed_round_div(mv * 255, full_scale);
    if (raw_delta < -127) {
        raw_delta = -127;
    } else if (raw_delta > 128) {
        raw_delta = 128;
    }
    raw = 128 - raw_delta;
    if (raw < 0) {
        raw = 0;
    } else if (raw > 255) {
        raw = 255;
    }
    return (uint8_t)raw;
}

void scope_cursor_level_sync_screen(void) {
    for (uint8_t i = 0; i < 2u; ++i) {
        scope_cursor_y[i] = scope_cursor_y_from_level_mv(scope_cursor_level_mv[i]);
    }
}

void scope_cursor_store_level_from_raw(uint8_t idx) {
    idx = idx ? 1u : 0u;
    scope_cursor_level_mv[idx] = scope_cursor_level_mv_from_raw(scope_cursor_y[idx]);
}

static int16_t scope_sine(uint16_t phase) {
    return scope_sine_lut[(phase >> 2) & 63u];
}

int16_t scope_sine_interp(uint16_t phase) {
    uint8_t index = (uint8_t)((phase >> 2) & 63u);
    uint8_t next = (uint8_t)((index + 1u) & 63u);
    uint8_t frac = (uint8_t)(phase & 3u);
    int16_t a = scope_sine_lut[index];
    int16_t b = scope_sine_lut[next];

    return (int16_t)(a + ((int16_t)(b - a) * frac + 2) / 4);
}

static int16_t scope_sim_y(uint16_t x, uint8_t ch2, int16_t center, int16_t amp) {
    uint16_t timebase = scope_safe_timebase();
    uint16_t step = (uint16_t)(2u + (timebase < 10u ? timebase : 10u));
    uint16_t phase = (uint16_t)(ui.scope_phase + x * step);

    if (ch2) {
        uint16_t p = (uint16_t)(phase + 80u);
        int16_t level = (p & 0x80u) ? (int16_t)-amp : amp;
        uint8_t edge = (uint8_t)(p & 0x1Fu);
        if (edge < 4u) {
            level = (int16_t)(level * edge / 4);
        }
        return (int16_t)(center + level);
    }

    int16_t fundamental = scope_sine(phase);
    int16_t harmonic = (int16_t)(scope_sine((uint16_t)(phase * 3u + 24u)) / 5);
    int16_t sample = (int16_t)(fundamental + harmonic);
    return (int16_t)(center - sample * amp / 64);
}

static uint32_t scope_isqrt_u32(uint32_t value) {
    uint32_t root = 0;
    uint32_t bit = 1ul << 30;

    while (bit > value) {
        bit >>= 2;
    }
    while (bit) {
        if (value >= root + bit) {
            value -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return root;
}

static uint8_t scope_measure_current_slot(void) {
    return scope_measure_hist_pos == 0u ? (uint8_t)(SCOPE_MEASURE_WINDOW - 1u) : (uint8_t)(scope_measure_hist_pos - 1u);
}

static int32_t scope_sample_mean_mv(uint8_t idx, uint32_t sum, uint16_t count) {
    if (!count) return 0;
    int32_t numerator = ((int32_t)sum - (int32_t)count * 128) * 754;
    int32_t divisor = (int32_t)count * scope_range_code_for_channel(idx);
    int32_t mv = (numerator + (numerator >= 0 ? divisor / 2 : -divisor / 2)) / divisor;
    return scope_probe_x10[idx] ? mv * 10 : mv;
}

static void scope_measure_history_store(uint8_t min0,
                                        uint8_t max0,
                                        uint16_t rms0,
                                        uint8_t min1,
                                        uint8_t max1,
                                        uint16_t rms1,
                                        uint32_t freq0,
                                        uint32_t freq1,
                                        int32_t mean0,
                                        int32_t mean1) {
    scope_mean_mv[0] = mean0;
    scope_mean_mv[1] = mean1;
    if (!scope_measure_hist_ready) {
        for (uint8_t i = 0; i < SCOPE_MEASURE_WINDOW; ++i) {
            scope_measure_min_hist[0][i] = min0;
            scope_measure_max_hist[0][i] = max0;
            scope_measure_rms_hist[0][i] = rms0;
            scope_measure_freq_hist[0][i] = freq0;
            scope_measure_min_hist[1][i] = min1;
            scope_measure_max_hist[1][i] = max1;
            scope_measure_rms_hist[1][i] = rms1;
            scope_measure_freq_hist[1][i] = freq1;
            scope_measure_mean_hist[0][i] = mean0;
            scope_measure_mean_hist[1][i] = mean1;
        }
        scope_measure_hist_pos = 1;
        scope_measure_hist_ready = 1;
        return;
    }

    scope_measure_min_hist[0][scope_measure_hist_pos] = min0;
    scope_measure_max_hist[0][scope_measure_hist_pos] = max0;
    scope_measure_rms_hist[0][scope_measure_hist_pos] = rms0;
    scope_measure_freq_hist[0][scope_measure_hist_pos] = freq0;
    scope_measure_min_hist[1][scope_measure_hist_pos] = min1;
    scope_measure_max_hist[1][scope_measure_hist_pos] = max1;
    scope_measure_rms_hist[1][scope_measure_hist_pos] = rms1;
    scope_measure_freq_hist[1][scope_measure_hist_pos] = freq1;
    scope_measure_mean_hist[0][scope_measure_hist_pos] = mean0;
    scope_measure_mean_hist[1][scope_measure_hist_pos] = mean1;
    ++scope_measure_hist_pos;
    if (scope_measure_hist_pos >= SCOPE_MEASURE_WINDOW) {
        scope_measure_hist_pos = 0;
    }
}

static void scope_compute_stats(void) {
    uint32_t sum0 = 0;
    uint32_t sum1 = 0;
    uint32_t sq0 = 0;
    uint32_t sq1 = 0;
    uint8_t min0 = 255;
    uint8_t min1 = 255;
    uint8_t max0 = 0;
    uint8_t max1 = 0;
    uint16_t start = scope_safe_timebase() < 21u ? 2u : 0u;
    uint16_t end = scope_safe_timebase() < 21u ? 2046u : SCOPE_VISIBLE_SAMPLE_COUNT;
    uint16_t count = 0;

    if (end > SCOPE_SAMPLE_COUNT) {
        end = SCOPE_SAMPLE_COUNT;
    }
    if (start >= end) {
        start = 0;
        end = SCOPE_SAMPLE_COUNT;
    }
    count = (uint16_t)(end - start);

    for (uint16_t i = start; i < end; ++i) {
        uint8_t s0 = scope_samples[(uint16_t)(i * 2u)];
        uint8_t s1 = scope_samples[(uint16_t)(i * 2u + 1u)];

        if (s0 < min0) {
            min0 = s0;
        }
        if (s0 > max0) {
            max0 = s0;
        }
        if (s1 < min1) {
            min1 = s1;
        }
        if (s1 > max1) {
            max1 = s1;
        }
        sum0 += s0;
        sum1 += s1;
        int16_t d0 = (int16_t)s0 - 128;
        int16_t d1 = (int16_t)s1 - 128;
        sq0 += (uint32_t)(d0 * d0);
        sq1 += (uint32_t)(d1 * d1);
    }

    if (!scope_ch_enabled[0]) {
        min0 = 128;
        max0 = 128;
        sum0 = (uint32_t)count * 128u;
        sq0 = 0;
    }
    if (!scope_ch_enabled[1]) {
        min1 = 128;
        max1 = 128;
        sum1 = (uint32_t)count * 128u;
        sq1 = 0;
    }

    scope_min_raw[0] = min0;
    scope_min_raw[1] = min1;
    scope_max_raw[0] = max0;
    scope_max_raw[1] = max1;
    scope_avg_raw[0] = (uint8_t)(sum0 / count);
    scope_avg_raw[1] = (uint8_t)(sum1 / count);
    scope_sq_sum_raw[0] = sq0;
    scope_sq_sum_raw[1] = sq1;
    scope_measure_history_store(min0,
                                max0,
                                (uint16_t)scope_isqrt_u32((sq0 + count / 2u) / count),
                                min1,
                                max1,
                                (uint16_t)scope_isqrt_u32((sq1 + count / 2u) / count),
                                scope_ch_enabled[0] ? scope_estimate_freq_hz_window(0, start, end, min0, max0) : 0,
                                scope_ch_enabled[1] ? scope_estimate_freq_hz_window(1, start, end, min1, max1) : 0,
                                scope_sample_mean_mv(0, sum0, count),
                                scope_sample_mean_mv(1, sum1, count));
}

static uint16_t scope_slow_roll_interval_ms(void) {
    uint32_t div_ms;
    uint32_t interval;

    div_ms = (scope_timebase_unit_ns[scope_safe_timebase()] + 50000u) / 100000u;
    if (!div_ms) {
        div_ms = 1u;
    }
    interval = (div_ms * SCOPE_X_DIVS + SCOPE_SLOW_ROLL_MAX_POINTS / 2u) /
               SCOPE_SLOW_ROLL_MAX_POINTS;
    if (interval < SCOPE_SLOW_ROLL_MIN_MS) {
        interval = SCOPE_SLOW_ROLL_MIN_MS;
    }
    if (interval > 60000u) {
        interval = 60000u;
    }
    return (uint16_t)interval;
}

static uint8_t scope_soft_roll_points_per_frame(void) {
    uint32_t div_ms = (scope_timebase_unit_ns[scope_safe_timebase()] + 50000u) / 100000u;
    uint32_t screen_ms;
    uint32_t points;

    if (!div_ms) {
        div_ms = 1u;
    }
    screen_ms = div_ms * SCOPE_X_DIVS;
    points = ((uint32_t)scope_slow_roll_interval_ms() * SCOPE_SLOW_ROLL_MAX_POINTS +
              screen_ms / 2u) / screen_ms;
    if (!points) {
        points = 1u;
    } else if (points > SCOPE_SOFT_ROLL_MAX_POINTS_PER_FRAME) {
        points = SCOPE_SOFT_ROLL_MAX_POINTS_PER_FRAME;
    }
    return (uint8_t)points;
}

static uint16_t scope_normal_frame_interval_ms(void) {
    uint8_t timebase = scope_safe_timebase();

    if (timebase >= 15u && timebase <= 18u) {
        return 20u;
    }
    if (timebase >= 13u) {
        return 30u;
    }
    return SCOPE_FRAME_MS;
}

uint16_t scope_frame_interval_ms(void) {
    return scope_slow_roll_active() ? scope_slow_roll_interval_ms() : scope_normal_frame_interval_ms();
}

static void scope_slow_roll_update_stats(void) {
    uint32_t sum0 = 0;
    uint32_t sum1 = 0;
    uint32_t sq0 = 0;
    uint32_t sq1 = 0;
    uint8_t min0 = 255;
    uint8_t min1 = 255;
    uint8_t max0 = 0;
    uint8_t max1 = 0;
    uint16_t count = scope_slow_roll_count ? scope_slow_roll_count : 1u;

    for (uint16_t i = 0; i < count; ++i) {
        uint8_t s0 = scope_slow_roll_raw_at(0, i);
        uint8_t s1 = scope_slow_roll_raw_at(1, i);
        int16_t d0 = (int16_t)s0 - 128;
        int16_t d1 = (int16_t)s1 - 128;

        if (s0 < min0) {
            min0 = s0;
        }
        if (s0 > max0) {
            max0 = s0;
        }
        if (s1 < min1) {
            min1 = s1;
        }
        if (s1 > max1) {
            max1 = s1;
        }
        sum0 += s0;
        sum1 += s1;
        sq0 += (uint32_t)(d0 * d0);
        sq1 += (uint32_t)(d1 * d1);
    }

    if (!scope_ch_enabled[0]) {
        min0 = 128;
        max0 = 128;
        sum0 = (uint32_t)count * 128u;
        sq0 = 0;
    }
    if (!scope_ch_enabled[1]) {
        min1 = 128;
        max1 = 128;
        sum1 = (uint32_t)count * 128u;
        sq1 = 0;
    }

    scope_min_raw[0] = min0;
    scope_min_raw[1] = min1;
    scope_max_raw[0] = max0;
    scope_max_raw[1] = max1;
    scope_avg_raw[0] = (uint8_t)(sum0 / count);
    scope_avg_raw[1] = (uint8_t)(sum1 / count);
    scope_sq_sum_raw[0] = sq0;
    scope_sq_sum_raw[1] = sq1;
    scope_measure_history_store(min0,
                                max0,
                                (uint16_t)scope_isqrt_u32((sq0 + count / 2u) / count),
                                min1,
                                max1,
                                (uint16_t)scope_isqrt_u32((sq1 + count / 2u) / count),
                                0,
                                0,
                                scope_sample_mean_mv(0, sum0, count),
                                scope_sample_mean_mv(1, sum1, count));
}

static void scope_soft_roll_store_point(uint8_t ch1, uint8_t ch2) {
    uint16_t write_index;

    if (scope_slow_roll_count < SCOPE_SLOW_ROLL_MAX_POINTS) {
        write_index = scope_slow_roll_count;
        ++scope_slow_roll_count;
    } else {
        write_index = scope_slow_roll_head;
        ++scope_slow_roll_head;
        if (scope_slow_roll_head >= SCOPE_SLOW_ROLL_MAX_POINTS) {
            scope_slow_roll_head = 0;
        }
    }
    scope_slow_roll_raw[0][write_index] = ch1;
    scope_slow_roll_raw[1][write_index] = ch2;
    ++scope_slow_roll_seq;
}

static uint8_t scope_trigger_crossed(uint8_t prev, uint8_t cur) {
    uint8_t level = ui.scope_trigger_level;

    if (ui.scope_trigger_edge) {
        return prev >= level && cur < level;
    }
    return prev <= level && cur > level;
}

static uint8_t scope_slow_roll_find_trigger(uint16_t count, uint16_t new_points, uint16_t *hit_index) {
    uint8_t src = scope_trigger_source_index();
    uint16_t start;

    if (!hit_index ||
        ui.scope_display != SCOPE_DISPLAY_YT ||
        !scope_ch_enabled[src] ||
        count < 2u ||
        !new_points) {
        return 0;
    }
    if (new_points >= count) {
        start = 1u;
    } else {
        start = (uint16_t)(count - new_points);
        if (!start) {
            start = 1u;
        }
    }
    for (uint16_t i = start; i < count; ++i) {
        if (scope_trigger_crossed(scope_slow_roll_raw_at(src, (uint16_t)(i - 1u)),
                                  scope_slow_roll_raw_at(src, i))) {
            *hit_index = i;
            return 1;
        }
    }
    return 0;
}

static uint16_t scope_slow_roll_index_seq(uint16_t hw_seq, uint16_t count, uint16_t index) {
    return (uint16_t)(hw_seq - count + 1u + index);
}

static uint8_t scope_seq_reached(uint16_t current, uint16_t target) {
    return (int16_t)(current - target) >= 0;
}

static uint8_t scope_slow_roll_seq_index(uint16_t sample_seq,
                                         uint16_t hw_seq,
                                         uint16_t count,
                                         uint16_t *index) {
    uint16_t oldest;
    uint16_t delta;

    if (!index || !count) {
        return 0;
    }
    oldest = (uint16_t)(hw_seq - count + 1u);
    delta = (uint16_t)(sample_seq - oldest);
    if (delta >= count) {
        return 0;
    }
    *index = delta;
    return 1;
}

static uint8_t scope_find_trigger_offset(const uint8_t *samples, uint16_t *offset) {
    uint8_t src = scope_trigger_source_index();
    uint16_t visible_samples = scope_visible_sample_count();
    uint16_t trigger_screen_pos = scope_trigger_screen_sample_pos();
    uint16_t first = trigger_screen_pos ? trigger_screen_pos : 1u;
    uint16_t last = (uint16_t)(SCOPE_SAMPLE_COUNT - visible_samples + trigger_screen_pos);

    if (!samples || !offset ||
        ui.scope_display != SCOPE_DISPLAY_YT ||
        !scope_ch_enabled[src]) {
        return 0;
    }

    for (uint16_t i = first; i <= last; ++i) {
        uint8_t prev = samples[(uint16_t)((i - 1u) * 2u + src)];
        uint8_t cur = samples[(uint16_t)(i * 2u + src)];
        if (scope_trigger_crossed(prev, cur)) {
            *offset = (uint16_t)(i - trigger_screen_pos);
            return 1;
        }
    }
    return 0;
}

static void scope_copy_capture_samples(void) {
    uint32_t *dst = (uint32_t *)(void *)scope_samples;
    const uint32_t *src = (const uint32_t *)(const void *)scope_capture_samples;

    for (uint16_t i = 0; i < (uint16_t)(SCOPE_SAMPLE_BYTES / 4u); ++i) {
        dst[i] = src[i];
    }
}

static uint8_t scope_trigger_accepts_capture(uint8_t found) {
    if (scope_auto_zero_active) {
        return 1;
    }
    if (scope_slow_roll_active()) {
        return 1;
    }
    if (ui.scope_display != SCOPE_DISPLAY_YT ||
        !scope_ch_enabled[scope_trigger_source_index()]) {
        return 1;
    }
    if (ui.scope_trigger_mode == SCOPE_TRIGGER_AUTO) {
        return 1;
    }
    return found;
}

uint8_t scope_poll_frame(void) {
    if (!scope_hw_enabled()) {
        scope_frame_valid = 0;
        ++scope_frame_id;
        if (ui.scope_display == SCOPE_DISPLAY_ROLL) {
            scope_roll_offset = (uint16_t)((scope_roll_offset + 19u) & (SCOPE_SAMPLE_COUNT - 1u));
        }
        scope_trace_invalidate();
        return 1;
    }

    uint16_t trigger_offset = 0;
    uint8_t trigger_found;
    uint8_t slow_roll = scope_slow_roll_active();

    if (slow_roll) {
        uint16_t hw_count = 0;
        uint16_t hw_seq = 0;
        uint8_t soft_roll = scope_soft_roll_active();
        uint8_t timebase_changed = scope_slow_roll_timebase != scope_safe_timebase();
        uint8_t added = 0;
        uint16_t prev_seq = scope_slow_roll_seq;
        uint16_t new_points = 0;
        uint16_t hit_index = 0;

        trigger_found = 0;
        if (timebase_changed) {
            scope_slow_roll_reset();
            prev_seq = scope_slow_roll_seq;
        }
        if (soft_roll) {
            uint8_t sample[2];
            uint8_t points = scope_soft_roll_points_per_frame();
            for (uint8_t i = 0; i < points; ++i) {
                if (!scope_hw_capture_point(sample, ui.scope_timebase)) {
                    break;
                }
                scope_soft_roll_store_point(sample[0], sample[1]);
                added = 1;
            }
            hw_count = scope_slow_roll_count;
            hw_seq = scope_slow_roll_seq;
            new_points = (uint16_t)(hw_seq - prev_seq);
        } else {
            if (timebase_changed) {
                scope_hw_slow_start(ui.scope_timebase);
            }
            if (!scope_hw_slow_snapshot(scope_slow_roll_raw[0],
                                        scope_slow_roll_raw[1],
                                        SCOPE_SLOW_ROLL_MAX_POINTS,
                                        &hw_count,
                                        &hw_seq)) {
                return 0;
            }
            scope_slow_roll_head = 0;
            new_points = (uint16_t)(hw_seq - prev_seq);
        }
        if (!hw_count) {
            return 0;
        }
        if (new_points > hw_count) {
            new_points = hw_count;
        }
        if ((!soft_roll && scope_slow_roll_seq == hw_seq && scope_frame_valid) ||
            (soft_roll && !added && scope_frame_valid)) {
            return 0;
        }
        scope_slow_roll_seq = hw_seq;
        scope_slow_roll_count = hw_count;
        if (ui.scope_trigger_mode != SCOPE_TRIGGER_AUTO) {
            trigger_found = scope_slow_roll_find_trigger(hw_count, new_points, &hit_index);
            if (!scope_roll_trigger_pending && trigger_found) {
                uint16_t trigger_pos = scope_trigger_screen_sample_pos();
                uint16_t post_samples = (SCOPE_SLOW_ROLL_MAX_POINTS - 1u) - trigger_pos;
                scope_roll_trigger_pending = 1u;
                scope_roll_trigger_seq = scope_slow_roll_index_seq(hw_seq, hw_count, hit_index);
                scope_roll_trigger_target_seq = (uint16_t)(scope_roll_trigger_seq + post_samples);
            }
            if (scope_roll_trigger_pending) {
                uint16_t trigger_pos = scope_trigger_screen_sample_pos();
                uint16_t current_index = 0;

                if (!scope_seq_reached(hw_seq, scope_roll_trigger_target_seq)) {
                    return 0;
                }
                if (scope_slow_roll_seq_index(scope_roll_trigger_seq,
                                              hw_seq,
                                              hw_count,
                                              &current_index)) {
                    scope_roll_display_offset = (int16_t)trigger_pos - (int16_t)current_index;
                } else {
                    scope_roll_display_offset = 0;
                }
                scope_roll_trigger_pending = 0;
                scope_roll_trigger_seq = 0;
                scope_roll_trigger_target_seq = 0;
                if (ui.scope_trigger_mode == SCOPE_TRIGGER_SINGLE) {
                    ui.running = 0;
                }
            } else {
                return 0;
            }
        } else {
            scope_roll_trigger_reset();
        }
        scope_frame_valid = 1;
        ++scope_frame_id;
        scope_trigger_locked = 0;
        scope_trigger_offset = 0;
        scope_slow_roll_update_stats();
        scope_auto_zero_service();
        scope_auto_channel_service();
        scope_trace_invalidate();
        return 1;
    }

    if (!scope_hw_capture(scope_capture_samples, SCOPE_SAMPLE_BYTES, scope_safe_timebase())) {
        return 0;
    }
    if (!scope_auto_zero_active &&
        ui.scope_display == SCOPE_DISPLAY_YT &&
        scope_ch_enabled[scope_trigger_source_index()]) {
        trigger_found = scope_find_trigger_offset(scope_capture_samples, &trigger_offset);
    } else {
        trigger_found = 0;
    }
    if (!scope_trigger_accepts_capture(trigger_found)) {
        return 0;
    }
    scope_copy_capture_samples();

    scope_frame_valid = 1;
    ++scope_frame_id;
    if (ui.scope_display == SCOPE_DISPLAY_ROLL) {
        scope_roll_offset = (uint16_t)((scope_roll_offset + 19u) & (SCOPE_SAMPLE_COUNT - 1u));
    }
    scope_compute_stats();
    scope_trigger_locked = trigger_found ? 1u : 0u;
    scope_trigger_offset = trigger_found ? trigger_offset : 0;
    if (trigger_found && ui.scope_trigger_mode == SCOPE_TRIGGER_SINGLE) {
        ui.running = 0;
    }
    scope_auto_zero_service();
    if (scope_auto_time_service()) {
        scope_trace_invalidate();
        return 1;
    }
    scope_auto_channel_service();
    scope_trace_invalidate();
    return 1;
}

void scope_apply_settings_keep_frame(uint8_t keep_frame) {
    scope_auto_zero_active = 0;
    scope_auto_zero_mask = 0;
    scope_auto_zero_stable_count = 0;
    if (!keep_frame) {
        scope_frame_valid = 0;
        scope_trigger_offset = 0;
        scope_trigger_locked = 0;
        scope_slow_roll_reset();
        scope_frame_age_ms = 0;
        scope_frame_measured_ms = 0;
    }
    scope_measure_hist_ready = 0;
    scope_measure_hist_pos = 0;
    if (!keep_frame) {
        scope_trace_invalidate();
    }
    scope_sanitize_state();
    scope_hw_slow_stop();
    scope_hw_configure_channels(ui.scope_timebase,
                                scope_vdiv_ch[0],
                                scope_vdiv_ch[1],
                                scope_coupling_dc[0],
                                scope_coupling_dc[1],
                                scope_bias_dac_for_channel(0),
                                scope_bias_dac_for_channel(1));
    if (scope_irq_roll_active()) {
        scope_hw_slow_start(ui.scope_timebase);
    }
}

void scope_apply_settings(void) {
    scope_apply_settings_keep_frame(0);
}

static int16_t scope_scaled_sample_y(uint8_t ch, uint8_t raw, int16_t center, int16_t amp, int16_t min_y, int16_t max_y) {
    int32_t mv = scope_raw_delta_mv(ch, raw);
    int32_t vdiv = (int32_t)scope_vdiv_mv_for_channel(ch);
    int32_t pixels;
    int32_t y;

    if (vdiv <= 0) {
        vdiv = 1;
    }
    pixels = (mv * amp) / (vdiv * 3);
    y = (int32_t)center - pixels;
    if (y < min_y) {
        return min_y;
    }
    if (y > max_y) {
        return max_y;
    }
    return (int16_t)y;
}

uint8_t scope_display_sample_raw(uint16_t x, uint8_t ch, uint16_t width) {
    if (!width) return 128u;
    if (x > width) x = width;
    uint16_t visible_samples = scope_visible_sample_count();
    uint16_t idx = (uint16_t)((uint32_t)x * (visible_samples - 1u) / width);
    if (ui.scope_display == SCOPE_DISPLAY_ROLL) {
        int32_t h_offset = scope_trigger_locked ? 0 : scope_h_pos_sample_offset();
        idx = (uint16_t)(((uint32_t)((int32_t)idx + (int32_t)scope_roll_offset + h_offset)) &
                         (SCOPE_SAMPLE_COUNT - 1u));
    } else {
        idx = (uint16_t)(scope_capture_window_start() + idx);
    }
    return scope_samples[(uint16_t)(idx * 2u + (ch ? 1u : 0u))];
}

int16_t scope_sample_y(uint16_t x,
                              uint8_t ch2,
                              int16_t center,
                              int16_t amp,
                              uint16_t width,
                              int16_t min_y,
                              int16_t max_y) {
    if (!scope_frame_valid || !width) {
        int16_t y = scope_sim_y(x, ch2, center, amp);
        if (y < min_y) {
            return min_y;
        }
        if (y > max_y) {
            return max_y;
        }
        return y;
    }

    return scope_scaled_sample_y(ch2 ? 1u : 0u,
                                 scope_display_sample_raw(x, ch2, width),
                                 center,
                                 amp,
                                 min_y,
                                 max_y);
}

uint8_t scope_sample_raw_at(uint16_t idx, uint8_t ch2) {
    idx &= (SCOPE_SAMPLE_COUNT - 1u);
    if (scope_frame_valid) {
        return scope_samples[(uint16_t)(idx * 2u + (ch2 ? 1u : 0u))];
    }

    uint16_t phase = (uint16_t)(((idx >> 3) + ui.scope_phase + (ch2 ? 64u : 0u)) & 0xFFu);
    int16_t sample = scope_sine_interp(phase);
    if (ch2) {
        sample = (int16_t)(sample * 3 / 4);
    }
    return (uint8_t)(128 + sample);
}

uint16_t scope_dim_color(uint16_t color) {
    if (color == C_CH1) {
        return RGB565(88, 65, 26);
    }
    return RGB565(18, 72, 82);
}

uint32_t scope_timebase_unit_ns_value(void) {
    return scope_timebase_unit_ns[scope_safe_timebase()];
}

uint32_t scope_sample_period_ns(void) {
    if (scope_safe_timebase() <= SCOPE_FAST_HW_TIMEBASE_MAX) {
        return SCOPE_FAST_HW_SAMPLE_NS;
    }

    uint32_t unit_ns = scope_timebase_unit_ns_value();

    return (unit_ns * 2u + 2u) / 5u;
}

uint32_t scope_vdiv_mv_for_channel(uint8_t idx) {
    uint8_t vdiv;
    uint32_t mv;

    if (idx >= 2u) {
        idx = 0;
    }
    vdiv = scope_vdiv_ch[idx] < SCOPE_VDIV_COUNT ? scope_vdiv_ch[idx] : 0u;
    mv = scope_vdiv_base_mv[vdiv];
    return scope_probe_x10[idx] ? mv * 10u : mv;
}

static uint16_t scope_range_code_for_channel(uint8_t idx) {
    uint8_t vdiv;

    if (idx >= 2u) {
        idx = 0;
    }
    vdiv = scope_vdiv_ch[idx] < SCOPE_VDIV_COUNT ? scope_vdiv_ch[idx] : 0u;
    return scope_vdiv_range_code[vdiv] ? scope_vdiv_range_code[vdiv] : 1u;
}

uint32_t scope_vdiv_mv(void) {
    return scope_vdiv_mv_for_channel(ui.active_ch == 2u ? 1u : 0u);
}

void scope_text_copy(char *dst, const char *src, uint8_t max_len) {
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

uint8_t scope_text_len(const char *text) {
    uint8_t len = 0;

    while (text[len]) {
        ++len;
    }
    return len;
}

int32_t scope_raw_delta_mv(uint8_t idx, uint8_t raw) {
    int32_t delta = (int32_t)raw - 128;
    int32_t numerator;
    int32_t mv;
    uint16_t range;

    if (idx >= 2u) {
        idx = 0;
    }
    range = scope_range_code_for_channel(idx);
    numerator = delta * 754;
    mv = numerator >= 0 ?
        (numerator + (int32_t)range / 2) / (int32_t)range :
        (numerator - (int32_t)range / 2) / (int32_t)range;
    return scope_probe_x10[idx] ? mv * 10 : mv;
}

static uint32_t scope_raw_span_mv(uint8_t idx, uint8_t raw_span) {
    uint32_t mv;
    uint16_t range;

    if (idx >= 2u) {
        idx = 0;
    }
    range = scope_range_code_for_channel(idx);
    mv = ((uint32_t)raw_span * 754u + range / 2u) / range;
    return scope_probe_x10[idx] ? mv * 10u : mv;
}

static uint32_t scope_estimate_freq_hz_window(uint8_t idx, uint16_t start, uint16_t end, uint8_t min_raw, uint8_t max_raw) {
    uint8_t level;
    uint8_t prev;
    uint16_t first = 0u;
    uint16_t last = 0u;
    uint16_t crossings = 0;
    uint32_t span_samples;
    float period_ns;

    if (idx >= 2u) {
        idx = 0;
    }
    if (end > SCOPE_SAMPLE_COUNT) {
        end = SCOPE_SAMPLE_COUNT;
    }
    if (start + 2u >= end) {
        return 0;
    }
    if ((uint8_t)(max_raw - min_raw) < 8u) {
        return 0;
    }
    level = (uint8_t)(((uint16_t)min_raw + (uint16_t)max_raw) / 2u);
    prev = scope_samples[(uint16_t)(start * 2u + idx)];
    for (uint16_t i = (uint16_t)(start + 1u); i < end; ++i) {
        uint8_t cur = scope_samples[(uint16_t)(i * 2u + idx)];
        if (prev <= level && cur > level) {
            if (!crossings) {
                first = i;
            }
            last = i;
            ++crossings;
        }
        prev = cur;
    }
    if (crossings < 2u || last <= first) {
        return 0;
    }
    span_samples = (uint32_t)(last - first);
    period_ns = ((float)span_samples * (float)scope_sample_period_ns()) / (float)(crossings - 1u);
    if (period_ns <= 0.0f) {
        return 0;
    }
    return (uint32_t)(1000000000.0f / period_ns);
}

static int32_t scope_filtered_mean_mv(uint8_t idx) {
    int32_t sum = 0;

    if (!scope_measure_hist_ready) return scope_mean_mv[idx];
    if (scope_safe_timebase() >= 17u) {
        return scope_measure_mean_hist[idx][scope_measure_current_slot()];
    }
    for (uint8_t i = 0; i < SCOPE_MEASURE_WINDOW; ++i) {
        sum += scope_measure_mean_hist[idx][i];
    }
    return (sum + (sum >= 0 ? SCOPE_MEASURE_WINDOW / 2 : -SCOPE_MEASURE_WINDOW / 2)) /
           SCOPE_MEASURE_WINDOW;
}

static uint8_t scope_filtered_min_raw(uint8_t idx) {
    uint32_t sum = 0;

    if (idx >= 2u) {
        idx = 0;
    }
    if (!scope_measure_hist_ready) {
        return scope_min_raw[idx];
    }
    if (scope_safe_timebase() >= 17u) {
        return scope_measure_min_hist[idx][scope_measure_current_slot()];
    }
    for (uint8_t i = 0; i < SCOPE_MEASURE_WINDOW; ++i) {
        sum += scope_measure_min_hist[idx][i];
    }
    return (uint8_t)((sum + SCOPE_MEASURE_WINDOW / 2u) / SCOPE_MEASURE_WINDOW);
}

static uint8_t scope_filtered_max_raw(uint8_t idx) {
    uint32_t sum = 0;

    if (idx >= 2u) {
        idx = 0;
    }
    if (!scope_measure_hist_ready) {
        return scope_max_raw[idx];
    }
    if (scope_safe_timebase() >= 17u) {
        return scope_measure_max_hist[idx][scope_measure_current_slot()];
    }
    for (uint8_t i = 0; i < SCOPE_MEASURE_WINDOW; ++i) {
        sum += scope_measure_max_hist[idx][i];
    }
    return (uint8_t)((sum + SCOPE_MEASURE_WINDOW / 2u) / SCOPE_MEASURE_WINDOW);
}

static uint16_t scope_filtered_rms_raw(uint8_t idx) {
    uint32_t sum = 0;

    if (idx >= 2u) {
        idx = 0;
    }
    if (!scope_measure_hist_ready) {
        return (uint16_t)scope_isqrt_u32(scope_sq_sum_raw[idx] / SCOPE_SAMPLE_COUNT);
    }
    if (scope_safe_timebase() >= 17u) {
        return scope_measure_rms_hist[idx][scope_measure_current_slot()];
    }
    for (uint8_t i = 0; i < SCOPE_MEASURE_WINDOW; ++i) {
        sum += scope_measure_rms_hist[idx][i];
    }
    return (uint16_t)((sum + SCOPE_MEASURE_WINDOW / 2u) / SCOPE_MEASURE_WINDOW);
}

static uint32_t scope_rms_raw_mv(uint8_t idx, uint16_t rms_raw) {
    uint32_t mv;
    uint16_t range;

    if (idx >= 2u) {
        idx = 0;
    }
    range = scope_range_code_for_channel(idx);
    mv = ((uint32_t)rms_raw * 754u + range / 2u) / range;
    return scope_probe_x10[idx] ? mv * 10u : mv;
}

static void scope_sort_u32(uint32_t values[SCOPE_MEASURE_WINDOW]) {
    for (uint8_t i = 0; i < SCOPE_MEASURE_WINDOW - 1u; ++i) {
        uint8_t swapped = 0;
        for (uint8_t j = (uint8_t)(SCOPE_MEASURE_WINDOW - 1u); j > i; --j) {
            if (values[j - 1u] > values[j]) {
                uint32_t tmp = values[j - 1u];
                values[j - 1u] = values[j];
                values[j] = tmp;
                swapped = 1;
            }
        }
        if (!swapped) {
            break;
        }
    }
}

static uint32_t scope_filtered_freq_hz(uint8_t idx) {
    uint32_t values[SCOPE_MEASURE_WINDOW];
    uint32_t sum = 0;

    if (idx >= 2u) {
        idx = 0;
    }
    if (!scope_measure_hist_ready) {
        return scope_estimate_freq_hz_window(idx, 0, SCOPE_SAMPLE_COUNT, scope_min_raw[idx], scope_max_raw[idx]);
    }
    for (uint8_t i = 0; i < SCOPE_MEASURE_WINDOW; ++i) {
        values[i] = scope_measure_freq_hist[idx][i];
    }
    scope_sort_u32(values);
    for (uint8_t i = SCOPE_FREQ_AVG_START; i < (uint8_t)(SCOPE_FREQ_AVG_START + SCOPE_FREQ_AVG_COUNT); ++i) {
        sum += values[i];
    }
    return (sum + SCOPE_FREQ_AVG_COUNT / 2u) / SCOPE_FREQ_AVG_COUNT;
}

void scope_measure_value_for(char out[12], uint8_t idx, uint8_t measure) {
    uint8_t min_raw;
    uint8_t max_raw;
    uint8_t span_raw;
    int32_t min_mv;
    int32_t max_mv;

    if (idx >= 2u) {
        idx = 0;
    }
    if (measure >= SCOPE_MEASURE_COUNT) {
        measure = SCOPE_MEASURE_VPP;
    }
    min_raw = scope_filtered_min_raw(idx);
    max_raw = scope_filtered_max_raw(idx);
    span_raw = max_raw >= min_raw ? (uint8_t)(max_raw - min_raw) : 0u;
    min_mv = scope_raw_delta_mv(idx, min_raw);
    max_mv = scope_raw_delta_mv(idx, max_raw);
    if (measure == SCOPE_MEASURE_VPP) {
        scope_format_measure_voltage(out, (int32_t)scope_raw_span_mv(idx, span_raw));
    } else if (measure == SCOPE_MEASURE_VMAX) {
        scope_format_measure_voltage(out, max_mv);
    } else if (measure == SCOPE_MEASURE_VMIN) {
        scope_format_measure_voltage(out, min_mv);
    } else if (measure == SCOPE_MEASURE_VAVG) {
        scope_format_measure_voltage(out, scope_filtered_mean_mv(idx));
    } else if (measure == SCOPE_MEASURE_VRMS) {
        scope_format_measure_voltage(out, (int32_t)scope_rms_raw_mv(idx, scope_filtered_rms_raw(idx)));
    } else {
        scope_format_frequency_reading(out, scope_filtered_freq_hz(idx));
    }
}

uint8_t scope_measure_enabled_count(uint8_t ch) {
    uint8_t count = 0;

    if (ch >= 2u || !scope_ch_enabled[ch]) {
        return 0;
    }
    for (uint8_t measure = 0; measure < SCOPE_MEASURE_COUNT; ++measure) {
        if (scope_measure_enabled_for(ch, measure)) {
            ++count;
        }
    }
    return count;
}

uint16_t scope_channel_color(uint8_t ch) {
    return ch == 2u ? C_CH2 : C_CH1;
}

uint16_t scope_channel_header_color(uint8_t ch) {
    uint8_t idx = ch == 2u ? 1u : 0u;

    if (!scope_ch_enabled[idx]) {
        return C_GRID;
    }
    return ui.active_ch == ch ? C_TEXT : scope_channel_color(ch);
}

int16_t scope_channel_center(int16_t base, uint8_t ch2) {
    int8_t pos = scope_ch_pos[ch2 ? 1u : 0u];

    return (int16_t)(base + (int16_t)pos);
}

uint8_t scope_h_value_outside_visible(void) {
    uint8_t value_timebase = scope_h_value_timebase < SCOPE_TIMEBASE_COUNT ?
        scope_h_value_timebase :
        scope_safe_timebase();
    uint32_t value_unit = scope_timebase_unit_ns[value_timebase];
    uint32_t visible_unit = scope_timebase_unit_ns[scope_safe_timebase()];
    uint8_t mag = (uint8_t)(scope_h_value_pos < 0 ? -scope_h_value_pos : scope_h_value_pos);
    uint32_t whole;
    uint32_t rem;
    uint32_t base;
    uint8_t remaining;
    uint8_t extra = 0;
    uint32_t acc = 0;

    if (!mag || !visible_unit) {
        return 0;
    }
    whole = value_unit / visible_unit;
    rem = value_unit % visible_unit;
    if (whole > (uint32_t)SCOPE_H_POS_LIMIT / mag) {
        return 1;
    }
    base = whole * mag;
    if (base > SCOPE_H_POS_LIMIT) {
        return 1;
    }
    remaining = (uint8_t)(SCOPE_H_POS_LIMIT - base);
    if (remaining >= mag || !rem) {
        return 0;
    }
    for (uint8_t i = 0; i < mag; ++i) {
        acc += rem;
        if (acc >= visible_unit) {
            acc -= visible_unit;
            ++extra;
        }
    }
    return (uint8_t)(extra > remaining || (extra == remaining && acc));
}

int16_t scope_raw_to_y(uint8_t ch, uint8_t raw, int16_t center, int16_t amp, uint16_t gy, uint16_t gh) {
    int16_t min_y = (int16_t)(gy + 1u);
    int16_t max_y = (int16_t)(gy + gh - 2u);

    return scope_scaled_sample_y(ch, raw, center, amp, min_y, max_y);
}

uint8_t scope_any_menu_open(void) {
    return (uint8_t)(ui.scope_move_mode || ui.scope_channel_menu || ui.scope_trigger_menu ||
                     ui.scope_measure_menu || ui.scope_cursor_menu);
}

uint8_t scope_softkey_menu_open(void) {
    return (uint8_t)(ui.scope_channel_menu || ui.scope_trigger_menu ||
                     ui.scope_measure_menu || ui.scope_cursor_menu);
}

void scope_clear_menus(void) {
    ui.scope_channel_menu = 0;
    ui.scope_trigger_menu = 0;
    ui.scope_measure_menu = 0;
    ui.scope_cursor_menu = 0;
    ui.scope_move_mode = 0;
}
