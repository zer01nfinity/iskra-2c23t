// Oscilloscope drawing: grid, traces, markers, chips and readouts.
#include "ui_internal.h"

static void scope_format_delta_time(char out[14]);
static void scope_format_delta_level(char out[14]);
static void scope_format_signed_mv(char out[11], int32_t mv);
static scope_trace_cache_t scope_trace_cache[2];
static const char *const scope_measure_labels[] = {"VPP", "VMAX", "VMIN", "VAVG", "VRMS", "FREQ"};
static const char *const scope_param_labels[] = {
    "VIEW", "ON", "PROBE", "V/DIV", "COUP", "ZERO", "POS", "TIME", "TRIG", "CUR",
    "SRC", "LEVEL", "MODE", "EDGE", "MEAS",
};

const char *scope_cursor_chip_label(void) {
    uint8_t mode = scope_safe_cursor();

    if (scope_fft_src == 4u && mode == SCOPE_CURSOR_BODE) {
        if (bode_cursor_sub == 1u) return "DB";
        if (bode_cursor_sub == 2u) return "DEG";
        return "F";
    }
    if ((scope_fft_src == 1u || scope_fft_src == 2u) && mode == SCOPE_CURSOR_TIME) {
        return "F";
    }
    return scope_cursor_short[mode];
}

static const char *scope_timebase_label(void) {
    return scope_timebases[scope_safe_timebase()];
}

const char *scope_timebase_chip_label(void) {
    return scope_timebases_short[scope_safe_timebase()];
}

const char *scope_vdiv_chip_label(void) {
    uint8_t idx = ui.active_ch == 2u ? 1u : 0u;
    uint8_t vdiv = scope_safe_vdiv();

    return scope_probe_x10[idx] ? scope_vdivs_x10_short[vdiv] : scope_vdivs_short[vdiv];
}

static const char *scope_vdiv_chip_label_for_channel(uint8_t idx) {
    uint8_t vdiv;

    if (idx >= 2u) {
        idx = 0;
    }
    vdiv = scope_vdiv_ch[idx] < SCOPE_VDIV_COUNT ? scope_vdiv_ch[idx] : 0u;
    return scope_probe_x10[idx] ? scope_vdivs_x10_short[vdiv] : scope_vdivs_short[vdiv];
}

static void draw_scope_scale_status(uint16_t y, uint16_t bg) {
    char ch1[10];
    char ch2[10];

    if (scope_ch_enabled[0]) {
        ch1[0] = 'C';
        ch1[1] = 'H';
        ch1[2] = '1';
        ch1[3] = ' ';
        scope_text_copy(&ch1[4], scope_vdiv_chip_label_for_channel(0), 6);
        lcd_text(0, y, ch1, C_CH1, bg, 2);
    }
    lcd_text_center(96, y, 72, scope_timebase_label(), C_TEXT, bg, 2);
    lcd_text_center(168, y, 56, ui.running ? (scope_slow_roll_active() ? "ROLL" : "RUN") : "HOLD",
                    ui.running ? C_DMM : C_WARN, bg, 2);
    if (scope_ch_enabled[1]) {
        ch2[0] = 'C';
        ch2[1] = 'H';
        ch2[2] = '2';
        ch2[3] = ' ';
        scope_text_copy(&ch2[4], scope_vdiv_chip_label_for_channel(1), 6);
        lcd_text(224, y, ch2, C_CH2, bg, 2);
    }
}

const char *scope_channel_enable_label(void) {
    return scope_ch_enabled[ui.active_ch == 2u ? 1u : 0u] ? "ON" : "OFF";
}

static const char *scope_param_label(uint8_t param) {
    if (param == SCOPE_PARAM_ENABLE && ui.scope_channel_menu) {
        return ui.active_ch == 2u ? "CH2" : "CH1";
    }
    if (param == SCOPE_PARAM_POSITION && !ui.scope_channel_menu) {
        return "MOVE";
    }
    return scope_param_labels[param];
}

const char *scope_probe_label(void) {
    return scope_probe_x10[ui.active_ch == 2u ? 1u : 0u] ? "X10" : "X1";
}

const char *scope_coupling_label(void) {
    return scope_coupling_dc[ui.active_ch == 2u ? 1u : 0u] ? "DC" : "AC";
}

const char *scope_zero_label(void) {
    static char label[5];
    uint8_t idx = ui.active_ch == 2u ? 1u : 0u;
    int16_t units = scope_zero_offset[idx];
    uint8_t mag = (uint8_t)(units < 0 ? -units : units);
    uint8_t pos = 0;

    if (scope_auto_zero_active) {
        return "CAL";
    }
    label[pos++] = units < 0 ? '-' : '+';
    if (mag >= 100u) {
        label[pos++] = (char)('0' + mag / 100u);
        mag %= 100u;
        label[pos++] = (char)('0' + mag / 10u);
    } else if (mag >= 10u) {
        label[pos++] = (char)('0' + mag / 10u);
    }
    label[pos++] = (char)('0' + mag % 10u);
    label[pos] = 0;
    return label;
}

const char *scope_position_label(void) {
    static char label[5];
    uint8_t idx = ui.active_ch == 2u ? 1u : 0u;
    int8_t pos = scope_ch_pos[idx];
    uint8_t mag = (uint8_t)(pos < 0 ? -pos : pos);
    uint8_t out = 0;

    label[out++] = pos < 0 ? '-' : '+';
    if (mag >= 10u) {
        label[out++] = (char)('0' + mag / 10u);
    }
    label[out++] = (char)('0' + mag % 10u);
    label[out] = 0;
    return label;
}

const char *scope_trigger_chip_label(void) {
    uint8_t mode = ui.scope_trigger_mode < SCOPE_TRIGGER_COUNT ? ui.scope_trigger_mode : SCOPE_TRIGGER_AUTO;

    return scope_trigger_short[mode];
}

const char *scope_trigger_source_label(void) {
    return ui.scope_trigger_source == 2u ? "CH2" : "CH1";
}

const char *scope_trigger_level_label(void) {
    static char label[11];
    uint8_t idx = scope_trigger_source_index();
    int32_t mv = ((int32_t)ui.scope_trigger_level - 128) *
                 (int32_t)scope_vdiv_mv_for_channel(idx) * 8 / 255;

    scope_format_signed_mv(label, mv);
    return label;
}

const char *scope_trigger_edge_label(void) {
    return ui.scope_trigger_edge ? "FALL" : "RISE";
}

const char *scope_measure_chip_label(void) {
    scope_sanitize_state();
    if (!scope_measure_visible) {
        return "OFF";
    }
    return scope_measure_labels[scope_measure_param];
}

static void draw_scope_param_chip(uint16_t x, uint16_t y, uint16_t w, uint8_t param) {
    uint8_t active = ui.scope_param == param;
    uint16_t accent = scope_menu_accent();
    uint16_t chip_bg = active ? accent : C_PANEL_2;
    uint16_t fg = active ? C_BG : C_MUTED;
    const char *value = scope_param_value(param);
    uint8_t value_scale = lcd_text_width(value, 2) <= w ? 2u : 1u;
    uint16_t value_y = (uint16_t)(y + (value_scale == 2u ? 13u : 18u));

    lcd_rect(x, y, w, 32, chip_bg);
    lcd_rect(x, y, w, 2, accent);
    lcd_text((uint16_t)(x + 6u), (uint16_t)(y + 4u), scope_param_label(param), fg, chip_bg, 1);
    lcd_text_center(x, value_y, w, value, fg, chip_bg, value_scale);
    if (active) {
        uint16_t text_w = lcd_text_width(value, value_scale);
        uint16_t underline_w = text_w;
        if (underline_w > w - 12u) {
            underline_w = (uint16_t)(w - 12u);
        }
        lcd_rect((uint16_t)(x + (w - underline_w) / 2u),
                 (uint16_t)(y + 29u),
                 underline_w,
                 2,
                 fg);
    }
}

void draw_scope_param_row(uint16_t x, uint16_t y) {
    scope_sanitize_state();
    for (uint8_t i = 0; i < (uint8_t)sizeof(scope_global_param_order); ++i) {
        draw_scope_param_chip((uint16_t)(x + (UI_PARAM_CHIP_W + UI_PARAM_CHIP_GAP) * i),
                              y,
                              UI_PARAM_CHIP_W,
                              scope_global_param_order[i]);
    }
}

void draw_scope_channel_param_row(uint16_t x, uint16_t y) {
    scope_sanitize_state();
    for (uint8_t i = 0; i < (uint8_t)sizeof(scope_channel_param_order); ++i) {
        draw_scope_param_chip((uint16_t)(x + (UI_PARAM_CHIP_W + UI_PARAM_CHIP_GAP) * i),
                              y,
                              UI_PARAM_CHIP_W,
                              scope_channel_param_order[i]);
    }
}

void draw_scope_trigger_param_row(uint16_t x, uint16_t y) {
    scope_sanitize_state();
    for (uint8_t i = 0; i < (uint8_t)sizeof(scope_trigger_param_order); ++i) {
        draw_scope_param_chip((uint16_t)(x + (UI_PARAM_CHIP_W + UI_PARAM_CHIP_GAP) * i),
                              y,
                              UI_PARAM_CHIP_W,
                              scope_trigger_param_order[i]);
    }
}

static const char *scope_measure_channel_state_label(uint8_t idx) {
    return scope_measure_enabled_for(idx, scope_measure_param) ? "ON" : "OFF";
}

static const char *scope_measure_visible_label(void) {
    return scope_measure_visible ? "ON" : "OFF";
}

static void draw_scope_measure_chip(uint16_t x,
                                    uint16_t y,
                                    uint16_t w,
                                    const char *label,
                                    const char *value,
                                    uint16_t accent,
                                    uint8_t active,
                                    uint8_t selected) {
    uint16_t bg = active ? accent : C_PANEL_2;
    uint16_t fg = active ? C_BG : C_MUTED;
    uint8_t value_scale = lcd_text_width(value, 2) <= w ? 2u : 1u;
    uint16_t value_y = (uint16_t)(y + (value_scale == 2u ? 13u : 18u));

    lcd_rect(x, y, w, 32, bg);
    lcd_rect(x, y, w, 2, accent);
    lcd_text((uint16_t)(x + 6u), (uint16_t)(y + 4u), label, fg, bg, 1);
    lcd_text_center(x, value_y, w, value, fg, bg, value_scale);
    if (selected) {
        uint16_t text_w = lcd_text_width(value, value_scale);
        uint16_t underline_w = text_w > (uint16_t)(w - 12u) ? (uint16_t)(w - 12u) : text_w;
        lcd_rect((uint16_t)(x + (w - underline_w) / 2u),
                 (uint16_t)(y + 29u),
                 underline_w,
                 2,
                 active ? fg : accent);
    }
}

void draw_scope_measure_param_row(uint16_t x, uint16_t y) {
    scope_sanitize_state();
    draw_scope_measure_chip(x,
                            y,
                            UI_PARAM_CHIP_W,
                            "CH1",
                            scope_measure_channel_state_label(0),
                            C_CH1,
                            ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_CH1,
                            ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_CH1);
    draw_scope_measure_chip((uint16_t)(x + UI_PARAM_CHIP_W + UI_PARAM_CHIP_GAP),
                            y,
                            UI_PARAM_CHIP_W,
                            "VALUE",
                            scope_measure_labels[scope_measure_param],
                            C_SCOPE,
                            ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_VALUE,
                            ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_VALUE);
    draw_scope_measure_chip((uint16_t)(x + (UI_PARAM_CHIP_W + UI_PARAM_CHIP_GAP) * 2u),
                            y,
                            UI_PARAM_CHIP_W,
                            "CH2",
                            scope_measure_channel_state_label(1),
                            C_CH2,
                            ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_CH2,
                            ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_CH2);
    draw_scope_measure_chip((uint16_t)(x + (UI_PARAM_CHIP_W + UI_PARAM_CHIP_GAP) * 3u),
                            y,
                            UI_PARAM_CHIP_W,
                            "MEAS",
                            scope_measure_visible_label(),
                            C_SCOPE,
                            ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_VISIBLE,
                            ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_VISIBLE);
}

static const char *scope_h_pos_label(void) {
    static char label[12];
    char number[11];
    int8_t pos = scope_h_value_pos;
    uint32_t mag = (uint32_t)(pos < 0 ? -pos : pos);
    uint32_t unit_ns = scope_timebase_unit_ns[scope_h_value_timebase < SCOPE_TIMEBASE_COUNT ?
                                               scope_h_value_timebase :
                                               scope_safe_timebase()];
    uint8_t out = 0;

    label[out++] = pos < 0 ? '-' : '+';
    if (unit_ns < 100u) {
        uint32_t ns = (mag * 60u * unit_ns + SCOPE_H_POS_LIMIT / 2u) / SCOPE_H_POS_LIMIT;
        if (ns < 1000u) {
            scope_format_u32(number, ns);
            out = scope_append_text(label, out, sizeof(label), number);
            out = scope_append_text(label, out, sizeof(label), "NS");
        } else {
            uint32_t us_x10 = (ns + 50u) / 100u;
            scope_format_u32(number, us_x10 / 10u);
            out = scope_append_text(label, out, sizeof(label), number);
            out = scope_append_text(label, out, sizeof(label), ".");
            if (out < (uint8_t)(sizeof(label) - 1u)) {
                label[out++] = (char)('0' + us_x10 % 10u);
                label[out] = 0;
            }
            out = scope_append_text(label, out, sizeof(label), "US");
        }
    } else if (unit_ns < 100000u) {
        uint32_t us_x10 = (mag * 6u * unit_ns + SCOPE_H_POS_LIMIT * 5u) /
            (SCOPE_H_POS_LIMIT * 10u);
        scope_format_u32(number, us_x10 / 10u);
        out = scope_append_text(label, out, sizeof(label), number);
        out = scope_append_text(label, out, sizeof(label), ".");
        if (out < (uint8_t)(sizeof(label) - 1u)) {
            label[out++] = (char)('0' + us_x10 % 10u);
            label[out] = 0;
        }
        out = scope_append_text(label, out, sizeof(label), "US");
    } else if (unit_ns < 100000000u) {
        uint32_t ms_x10 = (mag * 6u * (unit_ns / 1000u) + SCOPE_H_POS_LIMIT * 5u) /
            (SCOPE_H_POS_LIMIT * 10u);
        scope_format_u32(number, ms_x10 / 10u);
        out = scope_append_text(label, out, sizeof(label), number);
        out = scope_append_text(label, out, sizeof(label), ".");
        if (out < (uint8_t)(sizeof(label) - 1u)) {
            label[out++] = (char)('0' + ms_x10 % 10u);
            label[out] = 0;
        }
        out = scope_append_text(label, out, sizeof(label), "MS");
    } else {
        uint32_t s_x10 = (mag * 6u * (unit_ns / 1000000u) + SCOPE_H_POS_LIMIT * 5u) /
            (SCOPE_H_POS_LIMIT * 10u);
        scope_format_u32(number, s_x10 / 10u);
        out = scope_append_text(label, out, sizeof(label), number);
        out = scope_append_text(label, out, sizeof(label), ".");
        if (out < (uint8_t)(sizeof(label) - 1u)) {
            label[out++] = (char)('0' + s_x10 % 10u);
            label[out] = 0;
        }
        out = scope_append_text(label, out, sizeof(label), "S");
    }
    (void)out;
    return label;
}

static const char *scope_y_pos_label(void) {
    static char label[11];
    uint8_t idx = ui.active_ch == 2u ? 1u : 0u;
    int16_t pixels = (int16_t)(scope_visible_grid_mid_y() -
                               scope_channel_base_center_for(idx) -
                               (int16_t)scope_ch_pos[idx]);
    int32_t mv = scope_signed_round_div((int32_t)pixels *
                                             (int32_t)scope_vdiv_mv_for_channel(idx) *
                                             (int32_t)SCOPE_Y_DIVS,
                                         (int32_t)scope_visible_grid_height());

    scope_format_signed_mv(label, mv);
    return label;
}

static void scope_format_cursor_time_pos(char out[12], int16_t value, uint8_t timebase) {
    uint32_t unit_ns = scope_timebase_unit_ns[timebase < SCOPE_TIMEBASE_COUNT ?
                                              timebase :
                                              scope_safe_timebase()];
    char number[11];
    uint8_t n = 0;
    uint8_t negative = value < 0 ? 1u : 0u;
    uint16_t mag = negative ? (uint16_t)(-value) : (uint16_t)value;

    out[n++] = mag ? (negative ? '-' : '+') : '0';
    out[n] = 0;
    if (!mag) {
        return;
    }
    if (unit_ns < 100u) {
        uint32_t ns = (uint32_t)mag * SCOPE_X_DIVS * 10u * unit_ns / 255u;
        if (ns < 1000u) {
            scope_format_u32(number, ns);
            n = scope_append_text(out, n, 12, number);
            n = scope_append_text(out, n, 12, "N");
        } else {
            uint32_t us_x10 = (ns + 50u) / 100u;
            if (us_x10 < 1000u) {
                scope_format_u32(number, us_x10 / 10u);
                n = scope_append_text(out, n, 12, number);
                n = scope_append_text(out, n, 12, ".");
                if (n < 11u) {
                    out[n++] = (char)('0' + us_x10 % 10u);
                    out[n] = 0;
                }
            } else {
                scope_format_u32(number, us_x10 / 10u);
                n = scope_append_text(out, n, 12, number);
            }
            n = scope_append_text(out, n, 12, "U");
        }
    } else if (unit_ns < 100000u) {
        uint32_t us_x10 = ((uint32_t)mag * SCOPE_X_DIVS * unit_ns + 1275u) / 2550u;
        if (us_x10 >= 1000u) {
            scope_format_u32(number, us_x10 / 10u);
            n = scope_append_text(out, n, 12, number);
            n = scope_append_text(out, n, 12, "U");
            (void)n;
            return;
        }
        scope_format_u32(number, us_x10 / 10u);
        n = scope_append_text(out, n, 12, number);
        n = scope_append_text(out, n, 12, ".");
        if (n < 11u) {
                out[n++] = (char)('0' + us_x10 % 10u);
                out[n] = 0;
        }
        n = scope_append_text(out, n, 12, "U");
    } else if (unit_ns < 10000000u) {
        uint32_t ms_x10 = ((uint32_t)mag * SCOPE_X_DIVS * (unit_ns / 1000u) + 1275u) / 2550u;
        if (ms_x10 >= 1000u) {
            scope_format_u32(number, ms_x10 / 10u);
            n = scope_append_text(out, n, 12, number);
            n = scope_append_text(out, n, 12, "M");
            (void)n;
            return;
        }
        scope_format_u32(number, ms_x10 / 10u);
        n = scope_append_text(out, n, 12, number);
        n = scope_append_text(out, n, 12, ".");
        if (n < 11u) {
                out[n++] = (char)('0' + ms_x10 % 10u);
                out[n] = 0;
        }
        n = scope_append_text(out, n, 12, "M");
    } else {
        uint32_t s_x10 = ((uint32_t)mag * SCOPE_X_DIVS * (unit_ns / 10000000u) + 127u) / 255u;
        if (s_x10 >= 1000u) {
            scope_format_u32(number, s_x10 / 10u);
            n = scope_append_text(out, n, 12, number);
            n = scope_append_text(out, n, 12, "S");
            (void)n;
            return;
        }
        scope_format_u32(number, s_x10 / 10u);
        n = scope_append_text(out, n, 12, number);
        n = scope_append_text(out, n, 12, ".");
        if (n < 11u) {
            out[n++] = (char)('0' + s_x10 % 10u);
            out[n] = 0;
        }
        n = scope_append_text(out, n, 12, "S");
    }
    (void)n;
}

static const char *scope_cursor_slot_label(uint8_t idx) {
    if (scope_fft_src == 4u && ui.scope_cursor_mode == SCOPE_CURSOR_BODE) {
        if (bode_cursor_sub == 0u) return idx ? "F2" : "F1";
        if (bode_cursor_sub == 1u) return idx ? "DB2" : "DB1";
        return idx ? "P2" : "P1";
    }
    if (scope_fft_src == 4u) {
        if (ui.scope_cursor_mode == SCOPE_CURSOR_TIME) {
            return idx ? "DB2" : "DB1";
        }
        if (ui.scope_cursor_mode == SCOPE_CURSOR_LEVEL) {
            return idx ? "P2" : "P1";
        }
    }
    if ((scope_fft_src == 1u || scope_fft_src == 2u) && ui.scope_cursor_mode == SCOPE_CURSOR_TIME) {
        return idx ? "F2" : "F1";
    }
    if (ui.scope_cursor_mode == SCOPE_CURSOR_TIME) {
        return idx ? "T2" : "T1";
    }
    if (ui.scope_cursor_mode == SCOPE_CURSOR_LEVEL) {
        return idx ? "Y2" : "Y1";
    }
    return idx ? "C2" : "C1";
}

static void scope_format_signed_float(char out[12], float value, const char *suffix) {
    uint8_t pos = 0;
    uint32_t scaled;
    char number[11];

    if (value < 0) {
        out[pos++] = '-';
        value = -value;
    } else {
        out[pos++] = '+';
    }
    scaled = (uint32_t)(value * 10.0f + 0.5f);
    scope_format_u32(number, scaled / 10u);
    pos = scope_append_text(out, pos, 12, number);
    if (pos < 11u) {
        out[pos++] = '.';
    }
    if (pos < 11u) {
        out[pos++] = (char)('0' + scaled % 10u);
    }
    while (*suffix && pos < 11u) {
        out[pos++] = *suffix++;
    }
    out[pos] = 0;
}

static const char *scope_cursor_pos_label(uint8_t idx) {
    static char label[2][12];
    uint8_t steps = bode_clamp_steps(bode_steps);

    idx = idx ? 1u : 0u;
    if (ui.scope_cursor_mode == SCOPE_CURSOR_OFF) {
        label[idx][0] = '-';
        label[idx][1] = '-';
        label[idx][2] = 0;
    } else if (scope_fft_src == 4u && ui.scope_cursor_mode == SCOPE_CURSOR_BODE) {
        if (bode_cursor_sub == 0u) {
            uint8_t step = (uint8_t)((uint32_t)scope_cursor_x[idx] * (uint32_t)(steps - 1u) / 255u);
            scope_format_frequency_reading(label[idx], bode_step_freq_for(step, steps));
        } else {
            float val;
            if (bode_cursor_sub == 1u) {
                val = 20.0f - (float)scope_cursor_y[idx] * 80.0f / 255.0f;
                scope_format_signed_float(label[idx], val, "DB");
            } else {
                val = 180.0f - (float)scope_cursor_y[idx] * 360.0f / 255.0f;
                scope_format_signed_float(label[idx], val, "DEG");
            }
        }
    } else if ((scope_fft_src == 1u || scope_fft_src == 2u) && ui.scope_cursor_mode == SCOPE_CURSOR_TIME) {
        float effective_sample_ns = (float)scope_sample_period_ns();
        uint16_t vis = scope_visible_sample_count();
        if (vis > SCOPE_SAMPLE_COUNT) vis = SCOPE_SAMPLE_COUNT;
        if (vis > FFT_SIZE) {
            effective_sample_ns *= (float)(vis - 1u) / (float)(FFT_SIZE - 1u);
        }
        float sample_rate_hz = 1000000000.0f / effective_sample_ns;
        uint32_t freq = (uint32_t)(((float)scope_cursor_x[idx] / 255.0f) * (sample_rate_hz / 2.0f) + 0.5f);
        scope_format_frequency_reading(label[idx], freq);
    } else if (ui.scope_cursor_mode == SCOPE_CURSOR_TIME) {
        scope_format_cursor_time_pos(label[idx],
                                     scope_cursor_time_value[idx],
                                     scope_cursor_timebase[idx]);
    } else {
        int32_t mv = scope_cursor_level_mv[idx];
        int32_t abs_mv = mv < 0 ? -mv : mv;
        if (abs_mv >= 10000) {
            char number[11];
            uint8_t n = 0;
            label[idx][n++] = mv < 0 ? '-' : '+';
            scope_format_u32(number, (uint32_t)((abs_mv + 500) / 1000));
            n = scope_append_text(label[idx], n, sizeof(label[idx]), number);
            n = scope_append_text(label[idx], n, sizeof(label[idx]), "V");
            (void)n;
        } else {
            scope_format_signed_mv(label[idx], mv);
        }
    }
    return label[idx];
}

static const char *scope_cursor_delta_chip_label(void) {
    static char label[14];
    uint8_t steps = bode_clamp_steps(bode_steps);

    if (ui.scope_cursor_mode == SCOPE_CURSOR_OFF) {
        label[0] = '-';
        label[1] = '-';
        label[2] = 0;
    } else if (scope_fft_src == 4u && ui.scope_cursor_mode == SCOPE_CURSOR_BODE) {
        if (bode_cursor_sub == 0u) {
            uint8_t s0 = (uint8_t)((uint32_t)scope_cursor_x[0] * (uint32_t)(steps - 1u) / 255u);
            uint8_t s1 = (uint8_t)((uint32_t)scope_cursor_x[1] * (uint32_t)(steps - 1u) / 255u);
            uint32_t f0 = bode_step_freq_for(s0, steps);
            uint32_t f1 = bode_step_freq_for(s1, steps);
            uint32_t df = f0 > f1 ? f0 - f1 : f1 - f0;
            label[0] = 'D'; label[1] = 'F'; label[2] = ' ';
            scope_format_frequency_reading(&label[3], df);
        } else if (bode_cursor_sub == 1u) {
            float d0 = 20.0f - (float)scope_cursor_y[0] * 80.0f / 255.0f;
            float d1 = 20.0f - (float)scope_cursor_y[1] * 80.0f / 255.0f;
            float ddb = d0 > d1 ? d0 - d1 : d1 - d0;
            label[0] = 'D'; label[1] = 'D'; label[2] = ' ';
            scope_format_signed_float(&label[3], ddb, "DB");
        } else {
            float p0 = 180.0f - (float)scope_cursor_y[0] * 360.0f / 255.0f;
            float p1 = 180.0f - (float)scope_cursor_y[1] * 360.0f / 255.0f;
            float ddeg = p0 > p1 ? p0 - p1 : p1 - p0;
            label[0] = 'D'; label[1] = 'P'; label[2] = ' ';
            scope_format_signed_float(&label[3], ddeg, "DEG");
        }
    } else if ((scope_fft_src == 1u || scope_fft_src == 2u) && ui.scope_cursor_mode == SCOPE_CURSOR_TIME) {
        float eff_ns = (float)scope_sample_period_ns();
        uint16_t vis = scope_visible_sample_count();
        if (vis > SCOPE_SAMPLE_COUNT) vis = SCOPE_SAMPLE_COUNT;
        if (vis > FFT_SIZE) eff_ns *= (float)(vis - 1u) / (float)(FFT_SIZE - 1u);
        float sr_hz = 1000000000.0f / eff_ns;
        float f_max = sr_hz / 2.0f;
        uint32_t f0 = (uint32_t)((float)scope_cursor_x[0] / 255.0f * f_max + 0.5f);
        uint32_t f1 = (uint32_t)((float)scope_cursor_x[1] / 255.0f * f_max + 0.5f);
        uint32_t df = f0 > f1 ? f0 - f1 : f1 - f0;
        label[0] = 'D'; label[1] = 'F'; label[2] = ' ';
        scope_format_frequency_reading(&label[3], df);
    } else if (ui.scope_cursor_mode == SCOPE_CURSOR_TIME) {
        scope_format_delta_time(label);
    } else {
        scope_format_delta_level(label);
    }
    if ((label[0] == 'D') && (label[2] == ' ')) {
        return &label[3];
    }
    return label;
}

void draw_scope_cursor_param_row(uint16_t x, uint16_t y) {
    scope_sanitize_state();
    draw_scope_measure_chip(x,
                            y,
                            UI_PARAM_CHIP_W,
                            "DELTA",
                            scope_cursor_delta_chip_label(),
                            C_GRID,
                            0,
                            0);
    draw_scope_measure_chip((uint16_t)(x + UI_PARAM_CHIP_W + UI_PARAM_CHIP_GAP),
                            y,
                            UI_PARAM_CHIP_W,
                            "CURSOR",
                            scope_cursor_chip_label(),
                            C_SCOPE,
                            ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_MODE,
                            ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_MODE);
    draw_scope_measure_chip((uint16_t)(x + (UI_PARAM_CHIP_W + UI_PARAM_CHIP_GAP) * 2u),
                            y,
                            UI_PARAM_CHIP_W,
                            scope_cursor_slot_label(0),
                            scope_cursor_pos_label(0),
                            C_SCOPE,
                            ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_FIRST,
                            ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_FIRST);
    draw_scope_measure_chip((uint16_t)(x + (UI_PARAM_CHIP_W + UI_PARAM_CHIP_GAP) * 3u),
                            y,
                            UI_PARAM_CHIP_W,
                            scope_cursor_slot_label(1),
                            scope_cursor_pos_label(1),
                            C_SCOPE,
                            ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_SECOND,
                            ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_SECOND);
}

static void draw_scope_move_chip(uint16_t x,
                                 uint16_t y,
                                 uint16_t w,
                                 const char *label,
                                 const char *value,
                                 uint8_t active) {
    uint16_t accent = scope_channel_color(ui.active_ch);
    uint16_t bg = active ? accent : C_PANEL_2;
    uint16_t fg = active ? C_BG : C_MUTED;
    uint8_t value_scale = lcd_text_width(value, 2) <= w ? 2u : 1u;
    uint16_t value_y = (uint16_t)(y + (value_scale == 2u ? 13u : 18u));

    lcd_rect(x, y, w, 32, bg);
    lcd_rect(x, y, w, 2, accent);
    lcd_text((uint16_t)(x + 6u), (uint16_t)(y + 4u), label, fg, bg, 1);
    lcd_text_center(x, value_y, w, value, fg, bg, value_scale);
    if (active) {
        uint16_t text_w = lcd_text_width(value, value_scale);
        uint16_t underline_w = text_w > (uint16_t)(w - 12u) ? (uint16_t)(w - 12u) : text_w;
        lcd_rect((uint16_t)(x + (w - underline_w) / 2u), (uint16_t)(y + 29u), underline_w, 2, fg);
    }
}

void draw_scope_move_param_row(uint16_t x, uint16_t y) {
    draw_scope_move_chip(x,
                         y,
                         UI_PARAM_CHIP_W,
                         "MOVE",
                         ui.active_ch == 2u ? "CH2" : "CH1",
                         ui.scope_move_sel == SCOPE_MOVE_SEL_CHANNEL);
    draw_scope_move_chip((uint16_t)(x + UI_PARAM_CHIP_W + UI_PARAM_CHIP_GAP),
                         y,
                         UI_PARAM_CHIP_W,
                         "Y POS",
                         scope_y_pos_label(),
                         ui.scope_move_sel == SCOPE_MOVE_SEL_Y);
    draw_scope_move_chip((uint16_t)(x + (UI_PARAM_CHIP_W + UI_PARAM_CHIP_GAP) * 2u),
                         y,
                         UI_PARAM_CHIP_W,
                         "X POS",
                         scope_h_pos_label(),
                         ui.scope_move_sel == SCOPE_MOVE_SEL_X);
    draw_scope_move_chip((uint16_t)(x + (UI_PARAM_CHIP_W + UI_PARAM_CHIP_GAP) * 3u),
                         y,
                         UI_PARAM_CHIP_W,
                         "RESET",
                         "ZERO",
                         ui.scope_move_sel == SCOPE_MOVE_SEL_ZERO);
}

void scope_trace_invalidate(void) {
    if (ui.scope_afterglow) {
        for (uint8_t ch = 0; ch < 2u; ++ch) {
            if (scope_ch_enabled[ch] && scope_trace_cache[ch].valid) {
                scope_after_count[ch] = scope_trace_cache[ch].count;
                for (uint8_t i = 0; i < scope_trace_cache[ch].count; ++i) {
                    scope_after_y[ch][i] = scope_trace_cache[ch].y[i];
                }
                scope_after_valid[ch] = 1;
            } else if (!scope_ch_enabled[ch]) {
                scope_after_valid[ch] = 0;
            }
        }
    } else {
        scope_after_valid[0] = 0;
        scope_after_valid[1] = 0;
    }

    scope_trace_cache[0].valid = 0;
    scope_trace_cache[1].valid = 0;
}

void scope_format_u32(char *out, uint32_t value) {
    char tmp[11];
    uint8_t i = 0;
    uint8_t j = 0;

    if (!value) {
        out[0] = '0';
        out[1] = 0;
        return;
    }
    while (value && i < sizeof(tmp)) {
        tmp[i++] = (char)('0' + value % 10u);
        value /= 10u;
    }
    while (i) {
        out[j++] = tmp[--i];
    }
    out[j] = 0;
}

static void scope_format_delta_time(char out[14]) {
    uint8_t x0 = scope_cursor_x[0];
    uint8_t x1 = scope_cursor_x[1];
    uint8_t dx = x0 > x1 ? (uint8_t)(x0 - x1) : (uint8_t)(x1 - x0);
    uint32_t unit_ns = scope_timebase_unit_ns_value();
    char number[11];
    uint8_t n;

    out[0] = 'D';
    out[1] = 'T';
    out[2] = ' ';
    if (unit_ns < 100u) {
        uint32_t ns = (uint32_t)dx * SCOPE_X_DIVS * 10u * unit_ns / 255u;
        if (ns < 1000u) {
            scope_format_u32(number, ns);
            scope_text_copy(&out[3], number, 7);
            n = (uint8_t)(3u + scope_text_len(number));
            out[n++] = 'N';
            out[n++] = 'S';
            out[n] = 0;
            return;
        }
        uint32_t us_x10 = (ns + 50u) / 100u;
        scope_format_u32(number, us_x10 / 10u);
        scope_text_copy(&out[3], number, 7);
        n = (uint8_t)(3u + scope_text_len(number));
        out[n++] = '.';
        out[n++] = (char)('0' + us_x10 % 10u);
        out[n++] = 'U';
        out[n++] = 'S';
        out[n] = 0;
    } else if (unit_ns < 100000u) {
        uint32_t us_x10 = ((uint32_t)dx * SCOPE_X_DIVS * unit_ns + 1275u) / 2550u;
        scope_format_u32(number, us_x10 / 10u);
        scope_text_copy(&out[3], number, 7);
        n = (uint8_t)(3u + scope_text_len(number));
        out[n++] = '.';
        out[n++] = (char)('0' + us_x10 % 10u);
        out[n++] = 'U';
        out[n++] = 'S';
        out[n] = 0;
    } else if (unit_ns < 10000000u) {
        uint32_t ms_x10 = ((uint32_t)dx * SCOPE_X_DIVS * (unit_ns / 1000u) + 1275u) / 2550u;
        scope_format_u32(number, ms_x10 / 10u);
        scope_text_copy(&out[3], number, 7);
        n = (uint8_t)(3u + scope_text_len(number));
        out[n++] = '.';
        out[n++] = (char)('0' + ms_x10 % 10u);
        out[n++] = 'M';
        out[n++] = 'S';
        out[n] = 0;
    } else {
        uint32_t s_x10 = ((uint32_t)dx * SCOPE_X_DIVS * (unit_ns / 10000000u) + 127u) / 255u;
        scope_format_u32(number, s_x10 / 10u);
        scope_text_copy(&out[3], number, 7);
        n = (uint8_t)(3u + scope_text_len(number));
        out[n++] = '.';
        out[n++] = (char)('0' + s_x10 % 10u);
        out[n++] = 'S';
        out[n] = 0;
    }
}

static void scope_format_delta_level(char out[14]) {
    uint8_t y0 = scope_cursor_y[0];
    uint8_t y1 = scope_cursor_y[1];
    uint8_t dy = y0 > y1 ? (uint8_t)(y0 - y1) : (uint8_t)(y1 - y0);
    uint32_t mv = (uint32_t)dy * scope_vdiv_mv() * SCOPE_Y_DIVS / 255u;
    char number[11];
    uint8_t n;

    out[0] = 'D';
    out[1] = 'V';
    out[2] = ' ';
    if (mv < 1000u) {
        scope_format_u32(number, mv);
        scope_text_copy(&out[3], number, 7);
        n = (uint8_t)(3u + scope_text_len(number));
        out[n++] = 'M';
        out[n++] = 'V';
        out[n] = 0;
    } else {
        uint32_t v_x10 = (mv + 50u) / 100u;
        scope_format_u32(number, v_x10 / 10u);
        scope_text_copy(&out[3], number, 7);
        n = (uint8_t)(3u + scope_text_len(number));
        out[n++] = '.';
        out[n++] = (char)('0' + v_x10 % 10u);
        out[n++] = 'V';
        out[n] = 0;
    }
}

static void scope_format_mv(char out[10], uint32_t mv, const char *suffix) {
    char number[11];
    uint8_t n;

    if (mv < 1000u) {
        scope_format_u32(number, mv);
        scope_text_copy(out, number, 6);
        n = scope_text_len(number);
        out[n++] = 'M';
        out[n++] = 'V';
    } else {
        uint32_t v_x10 = (mv + 50u) / 100u;
        scope_format_u32(number, v_x10 / 10u);
        scope_text_copy(out, number, 6);
        n = scope_text_len(number);
        out[n++] = '.';
        out[n++] = (char)('0' + v_x10 % 10u);
        out[n++] = 'V';
    }
    while (*suffix && n < 9u) {
        out[n++] = *suffix++;
    }
    out[n] = 0;
}

static void scope_format_signed_mv(char out[11], int32_t mv) {
    char mag[10];
    uint32_t abs_mv;
    uint8_t pos = 0;

    if (mv < 0) {
        out[pos++] = '-';
        abs_mv = (uint32_t)(-mv);
    } else {
        out[pos++] = '+';
        abs_mv = (uint32_t)mv;
    }
    scope_format_mv(mag, abs_mv, "");
    for (uint8_t i = 0; mag[i] && pos < 10u; ++i) {
        out[pos++] = mag[i];
    }
    out[pos] = 0;
}

void scope_format_measure_voltage(char out[12], int32_t mv) {
    char number[11];
    uint32_t abs_mv;
    uint32_t frac;
    uint8_t pos = 0;
    uint8_t max_int_chars;

    if (mv < 0) {
        out[pos++] = '-';
        abs_mv = (uint32_t)(-mv);
        max_int_chars = 4;
    } else {
        abs_mv = (uint32_t)mv;
        max_int_chars = 5;
    }
    scope_format_u32(number, abs_mv / 1000u);
    for (uint8_t i = 0; number[i] && i < max_int_chars; ++i) {
        out[pos++] = number[i];
    }
    frac = abs_mv % 1000u;
    out[pos++] = '.';
    out[pos++] = (char)('0' + (frac / 100u) % 10u);
    out[pos++] = (char)('0' + (frac / 10u) % 10u);
    out[pos++] = (char)('0' + frac % 10u);
    out[pos++] = 'V';
    out[pos] = 0;
}


static void draw_scope_cursor_readout(uint16_t gx, uint16_t gy, uint16_t gw, uint16_t gh, uint16_t bg) {
    (void)gx;
    (void)gy;
    (void)gw;
    (void)gh;
    (void)bg;
}

void draw_scope_calibration_overlay(void) {
    uint16_t x = 38;
    uint16_t y = 78;
    uint16_t w = 244;
    uint16_t h = 84;
    uint16_t box_bg = C_TEXT;
    uint16_t box_fg = C_BG;
    uint16_t done;

    if (!scope_auto_zero_active) {
        return;
    }

    lcd_rect(x, y, w, h, box_bg);
    lcd_frame(x, y, w, h, C_SCOPE);
    lcd_rect(x, y, w, 4, C_SCOPE);
    lcd_text_center(x, (uint16_t)(y + 13u), w, "BASELINE CAL", box_fg, box_bg, 2);
    if ((scope_auto_zero_mask & 0x03u) == 0x03u) {
        uint16_t ch1_w = lcd_text_width("CH1", 2);
        uint16_t sep_w = lcd_text_width(" & ", 2);
        uint16_t ch2_w = lcd_text_width("CH2", 2);
        uint16_t tx = (uint16_t)(x + (w - ch1_w - sep_w - ch2_w) / 2u);
        lcd_text(tx, (uint16_t)(y + 38u), "CH1", C_CH1, box_bg, 2);
        tx = (uint16_t)(tx + ch1_w);
        lcd_text(tx, (uint16_t)(y + 38u), " & ", box_fg, box_bg, 2);
        tx = (uint16_t)(tx + sep_w);
        lcd_text(tx, (uint16_t)(y + 38u), "CH2", C_CH2, box_bg, 2);
    } else if (scope_auto_zero_mask & 0x02u) {
        lcd_text_center(x, (uint16_t)(y + 38u), w, "CH2", C_CH2, box_bg, 2);
    } else {
        lcd_text_center(x, (uint16_t)(y + 38u), w, "CH1", C_CH1, box_bg, 2);
    }
    lcd_text_center(x, (uint16_t)(y + 58u), w, "REMOVE PROBE  WAIT", C_PANEL_2, box_bg, 1);
    done = (uint16_t)(120u - (scope_auto_zero_steps_left > 120u ? 120u : scope_auto_zero_steps_left));
    lcd_frame((uint16_t)(x + 18u), (uint16_t)(y + 72u), (uint16_t)(w - 36u), 5, C_GRID);
    lcd_rect((uint16_t)(x + 19u),
             (uint16_t)(y + 73u),
             (uint16_t)(((uint32_t)(w - 38u) * done) / 120u),
             3,
             C_SCOPE);
}

void scope_format_frequency_reading(char out[12], uint32_t hz) {
    char number[11];
    uint32_t value_x10;
    const char *unit;
    uint8_t n;

    if (hz < 1000u) {
        value_x10 = hz * 10u;
        unit = "HZ";
    } else if (hz < 1000000u) {
        value_x10 = (hz + 50u) / 100u;
        unit = "KHZ";
    } else {
        value_x10 = (hz + 50000u) / 100000u;
        unit = "MHZ";
    }
    scope_format_u32(number, value_x10 / 10u);
    scope_text_copy(out, number, 8);
    n = scope_text_len(number);
    out[n++] = '.';
    out[n++] = (char)('0' + value_x10 % 10u);
    while (*unit && n < 11u) {
        out[n++] = *unit++;
    }
    out[n] = 0;
}

static void draw_scope_measure_text(uint16_t left,
                                    uint16_t right,
                                    uint16_t y,
                                    uint8_t measure,
                                    uint8_t idx,
                                    uint16_t color,
                                    uint16_t bg,
                                    uint8_t align_right) {
    char value[12];
    const char *label;
    uint16_t width = right > left ? (uint16_t)(right - left) : 0u;
    uint16_t label_w;
    uint16_t value_w;
    uint16_t total_w;
    uint16_t x = left;
    uint8_t value_scale = 2;

    (void)bg;
    if (measure >= SCOPE_MEASURE_COUNT) {
        measure = SCOPE_MEASURE_VPP;
    }
    label = scope_measure_labels[measure];
    scope_measure_value_for(value, idx, measure);

    label_w = lcd_text_width(label, 1);
    value_w = lcd_text_width(value, value_scale);
    total_w = (uint16_t)(label_w + 4u + value_w);
    if (total_w > width) {
        value_scale = 1;
        value_w = lcd_text_width(value, value_scale);
        total_w = (uint16_t)(label_w + 4u + value_w);
    }
    if (align_right && total_w < width) {
        x = (uint16_t)(right - total_w);
    }

    lcd_text_transparent(x, (uint16_t)(y + (value_scale == 2u ? 4u : 0u)), label, color, 1);
    lcd_text_transparent((uint16_t)(x + label_w + 4u), y, value, color, value_scale);
}

static void draw_scope_measure_readout(uint16_t gx, uint16_t gy, uint16_t gw, uint16_t gh, uint16_t bg) {
    enum {
        ROW_H = 18,
        BOTTOM_PAD = 20,
    };
    uint16_t mid = (uint16_t)(gx + gw / 2u);
    uint16_t ch1_right = mid > 4u ? (uint16_t)(mid - 4u) : mid;
    uint16_t ch2_left = (uint16_t)(mid + 4u);
    uint16_t bottom_y = (uint16_t)(gy + gh - BOTTOM_PAD);

    if (!scope_measure_visible || !scope_frame_valid) {
        return;
    }
    scope_sanitize_state();
    for (uint8_t ch = 0; ch < 2u; ++ch) {
        uint8_t count = scope_measure_enabled_count(ch);
        uint16_t y;

        if (!scope_ch_enabled[ch]) {
            continue;
        }
        if (!count) {
            continue;
        }
        y = (uint16_t)(bottom_y - (uint16_t)(count - 1u) * ROW_H);
        for (uint8_t measure = 0; measure < SCOPE_MEASURE_COUNT; ++measure) {
            if (!scope_measure_enabled_for(ch, measure)) {
                continue;
            }
            if (ch == 0u) {
                draw_scope_measure_text(gx, ch1_right, y, measure, ch, C_CH1, bg, 0);
            } else {
                draw_scope_measure_text(ch2_left, (uint16_t)(gx + gw), y, measure, ch, C_CH2, bg, 1);
            }
            y = (uint16_t)(y + ROW_H);
        }
    }
}

static void draw_scope_channel_headers(uint16_t ch1_x, uint16_t ch2_x, uint16_t y, uint16_t bg) {
    if (scope_ch_enabled[0]) {
        lcd_text(ch1_x, y, "CH1", scope_channel_header_color(1), bg, 1);
    }
    if (scope_ch_enabled[1]) {
        lcd_text(ch2_x, y, "CH2", scope_channel_header_color(2), bg, 1);
    }
}

static void draw_scope_move_marker(uint16_t gx, int16_t y, uint16_t color, char label[2], uint16_t bg) {
    int16_t cy = y;

    if (cy < 7) {
        cy = 7;
    } else if (cy > (int16_t)(LCD_HEIGHT - 8u)) {
        cy = (int16_t)(LCD_HEIGHT - 8u);
    }

    for (int8_t dy = -5; dy <= 5; ++dy) {
        uint8_t mag = (uint8_t)(dy < 0 ? -dy : dy);
        uint8_t len = (uint8_t)(12u - mag);
        lcd_rect((uint16_t)(gx + 1u), (uint16_t)(cy + dy), len, 1, color);
    }
    lcd_rect((uint16_t)(gx + 2u), (uint16_t)(cy - 3), 5, 7, color);
    lcd_text((uint16_t)(gx + 3u), (uint16_t)(cy - 4), label, C_BG, color, 1);
    (void)bg;
}

static void draw_scope_hpos_label(int16_t x, uint16_t gy, uint16_t bg, uint8_t outside) {
    int16_t cx = x;
    const char *label = outside ? (scope_h_value_pos < 0 ? "<<" : ">>") : scope_h_pos_label();
    uint16_t label_w = lcd_text_width(label, 1);
    uint16_t label_x;
    uint16_t label_y = gy >= 9u ? (uint16_t)(gy - 9u) : 0u;

    if (!outside && !scope_h_value_pos) {
        return;
    }
    if (cx < 1) {
        cx = 1;
    } else if (cx > (int16_t)(LCD_WIDTH - 2u)) {
        cx = (int16_t)(LCD_WIDTH - 2u);
    }
    label_x = cx > (int16_t)(label_w / 2u) ? (uint16_t)(cx - (int16_t)(label_w / 2u)) : 0u;
    if (label_x > LCD_WIDTH - label_w) {
        label_x = (uint16_t)(LCD_WIDTH - label_w);
    }
    lcd_text(label_x, label_y, label, C_TEXT, bg, 1);
}

static void draw_scope_hpos_line(int16_t x, uint16_t gy, uint16_t bg, uint8_t outside) {
    int16_t cx = x;

    if (cx < 1) {
        cx = 1;
    } else if (cx > (int16_t)(LCD_WIDTH - 2u)) {
        cx = (int16_t)(LCD_WIDTH - 2u);
    }
    lcd_rect((uint16_t)cx, gy, 2, 10, C_TEXT);
    draw_scope_hpos_label(cx, gy, bg, outside);
}

static void draw_scope_hpos_marker(int16_t x, uint16_t gy) {
    int16_t cx = x;
    uint16_t top_y = gy >= 8u ? (uint16_t)(gy - 8u) : 0u;
    uint16_t color = C_TEXT;

    if (cx < 5) {
        cx = 5;
    } else if (cx > (int16_t)(LCD_WIDTH - 6u)) {
        cx = (int16_t)(LCD_WIDTH - 6u);
    }

    for (int8_t dx = -4; dx <= 4; ++dx) {
        uint8_t mag = (uint8_t)(dx < 0 ? -dx : dx);
        uint8_t len = (uint8_t)(9u - mag);
        lcd_rect((uint16_t)(cx + dx), top_y, 1, len, color);
    }
    lcd_rect((uint16_t)(cx - 2), (uint16_t)(top_y + 2u), 5, 4, color);
}

static void draw_scope_hpos_indicator(uint16_t gx, uint16_t gy, uint16_t gw, uint16_t gh, uint16_t bg) {
    int16_t center;
    int16_t x;
    uint16_t range;
    uint8_t outside;

    if (ui.scope_display == SCOPE_DISPLAY_XY) {
        return;
    }

    range = (uint16_t)(gw / 2u - 1u);
    center = (int16_t)(gx + gw / 2u);
    x = (int16_t)(center + ((int16_t)scope_h_pos * (int16_t)range) / SCOPE_H_POS_LIMIT);
    outside = scope_h_value_outside_visible();
    if (ui.scope_move_mode && ui.scope_move_sel == SCOPE_MOVE_SEL_X) {
        draw_scope_hpos_marker(x, gy);
        if (outside) {
            draw_scope_hpos_label(x, gy, bg, 1);
        }
    } else {
        draw_scope_hpos_line(x, gy, bg, outside);
    }

    (void)center;
    (void)range;
    (void)gh;
    (void)bg;
}

static void draw_scope_channel_markers(uint16_t gx,
                                       uint16_t gy,
                                       uint16_t gh,
                                       int16_t ch1_center,
                                       int16_t ch2_center,
                                       uint16_t bg) {
    int16_t centers[2] = {ch1_center, ch2_center};

    for (uint8_t i = 0; i < 2u; ++i) {
        int16_t y = centers[i];
        uint16_t color = scope_channel_color((uint8_t)(i + 1u));
        char label[2] = {(char)('1' + i), 0};

        if (!scope_ch_enabled[i]) {
            continue;
        }
        if (y < (int16_t)(gy + 2u)) {
            y = (int16_t)(gy + 2u);
        } else if (y > (int16_t)(gy + gh - 8u)) {
            y = (int16_t)(gy + gh - 8u);
        }
        if (ui.scope_move_mode &&
            ui.active_ch == i + 1u &&
            (ui.scope_move_sel == SCOPE_MOVE_SEL_CHANNEL ||
             ui.scope_move_sel == SCOPE_MOVE_SEL_Y)) {
            draw_scope_move_marker(gx, y, color, label, bg);
            continue;
        }
        lcd_rect(gx, (uint16_t)y, 6, 2, color);
        lcd_text(gx >= 7u ? (uint16_t)(gx - 7u) : 0u,
                 y >= 3 ? (uint16_t)(y - 3) : 0u,
                 label,
                 ui.active_ch == i + 1u ? C_TEXT : color,
                 ui.chrome_visible ? C_BG : bg,
                 1);
    }
}

static void draw_scope_trigger_line(uint16_t gx, uint16_t gy, uint16_t gw, uint16_t gh, uint16_t bg) {
    int16_t y;
    uint8_t src = scope_trigger_source_index();
    uint16_t color = ui.scope_trigger_mode == SCOPE_TRIGGER_SINGLE ? C_WARN : scope_channel_color((uint8_t)(src + 1u));
    char level[11];
    char edge[2] = {ui.scope_trigger_edge ? 'F' : 'R', 0};
    int32_t mv = scope_raw_delta_mv(src, ui.scope_trigger_level);
    int16_t center;
    int16_t delta;
    int16_t amp = ui.chrome_visible ? 48 : 64;

    if (ui.scope_display == SCOPE_DISPLAY_XY ||
        !scope_ch_enabled[src]) {
        return;
    }
    center = scope_channel_center(scope_channel_base_center_for(src), src);
    delta = (int16_t)ui.scope_trigger_level - 128;
    y = (int16_t)(center - (delta * amp) / 96);
    if (y < (int16_t)(gy + 1u)) {
        y = (int16_t)(gy + 1u);
    } else if (y > (int16_t)(gy + gh - 2u)) {
        y = (int16_t)(gy + gh - 2u);
    }
    for (uint16_t x = (uint16_t)(gx + 1u); x < (uint16_t)(gx + gw - 1u); x = (uint16_t)(x + 8u)) {
        lcd_rect(x, (uint16_t)y, 5, 1, color);
    }
    scope_format_signed_mv(level, mv);
    lcd_text((uint16_t)(gx + gw - 58u),
             (uint16_t)(y > (int16_t)(gy + 9u) ? y - 8 : y + 2),
             level,
             color,
             bg,
             1);
    lcd_text((uint16_t)(gx + gw - 10u),
             (uint16_t)(y > (int16_t)(gy + 9u) ? y - 8 : y + 2),
             edge,
             color,
             bg,
             1);
}



static void draw_scope_afterglow_trace(uint8_t ch,
                                       int16_t x0,
                                       uint16_t width,
                                       uint16_t color) {
    if (!ui.scope_afterglow || !scope_after_valid[ch] || scope_after_count[ch] < 2u) {
        return;
    }
    if (ch >= 2u || !scope_ch_enabled[ch]) {
        return;
    }

    if (ch == 0 && (scope_hide_traces == 1 || scope_hide_traces == 3)) {
        return;
    }
    if (ch == 1 && (scope_hide_traces == 2 || scope_hide_traces == 3)) {
        return;
    }

    int16_t prev_x = x0;
    int16_t prev_y = scope_after_y[ch][0];
    uint16_t i = SCOPE_TRACE_STEP;
    uint16_t dim = scope_dim_color(color);

    for (uint8_t point = 1; point < scope_after_count[ch]; ++point, i = (uint16_t)(i + SCOPE_TRACE_STEP)) {
        if (i > width + SCOPE_TRACE_STEP) {
            break;
        }
        int16_t x = (int16_t)(x0 + i);
        int16_t y = scope_after_y[ch][point];
        lcd_line(prev_x, prev_y, x, y, dim);
        prev_x = x;
        prev_y = y;
    }
}

static void draw_scope_xy(uint16_t gx, uint16_t gy, uint16_t gw, uint16_t gh, uint16_t color) {
    int16_t prev_x = -1;
    int16_t prev_y = -1;
    uint16_t start = ui.scope_display == SCOPE_DISPLAY_ROLL ? scope_roll_offset : 0u;

    if (!scope_ch_enabled[0] || !scope_ch_enabled[1]) {
        return;
    }

    if (scope_hide_traces > 0) {
        return;
    }

    for (uint16_t i = 0; i < SCOPE_SAMPLE_COUNT; i = (uint16_t)(i + 16u)) {
        uint16_t idx = (uint16_t)((start + i) & (SCOPE_SAMPLE_COUNT - 1u));
        uint8_t raw_x = scope_sample_raw_at(idx, 0);
        uint8_t raw_y = scope_sample_raw_at(idx, 1);
        int16_t x = (int16_t)(gx + 2u + (uint32_t)raw_x * (gw - 5u) / 255u);
        int16_t y = (int16_t)(gy + gh - 3u - (uint32_t)raw_y * (gh - 5u) / 255u);

        if (prev_x >= 0) {
            lcd_line(prev_x, prev_y, x, y, color);
        } else {
            lcd_rect((uint16_t)x, (uint16_t)y, 1, 1, color);
        }
        prev_x = x;
        prev_y = y;
    }
}

static void draw_scope_cursors(uint16_t gx, uint16_t gy, uint16_t gw, uint16_t gh, uint16_t bg) {
    (void)bg;
    if (scope_fft_src == 4u && ui.scope_cursor_mode == SCOPE_CURSOR_BODE) {
        uint16_t half_h = (uint16_t)(gh / 2u);
        uint8_t sub = bode_cursor_sub;
        for (uint8_t i = 0; i < 2u; ++i) {
            uint16_t color = i == ui.scope_cursor_sel ? C_TEXT : C_MUTED;
            if (sub == 0u) {
                uint16_t x = (uint16_t)(gx + 1u + (uint32_t)scope_cursor_x[i] * (gw - 3u) / 255u);
                lcd_rect(x, (uint16_t)(gy + 1u), 1, (uint16_t)(gh - 2u), color);
                lcd_text((uint16_t)(x > 8u ? x - 7u : x), (uint16_t)(gy + 3u), i ? "F2" : "F1", color, bg, 1);
            } else {
                uint16_t base = (sub == 1u) ? gy : (uint16_t)(gy + half_h);
                uint16_t y = (uint16_t)(base + 1u + (uint32_t)scope_cursor_y[i] * (half_h - 3u) / 255u);
                lcd_rect((uint16_t)(gx + 1u), y, (uint16_t)(gw - 2u), 1, color);
                const char *cl = (sub == 1u) ? (i ? "DB2" : "DB1") : (i ? "P2" : "P1");
                lcd_text((uint16_t)(gx + 4u), (uint16_t)(y > 8u ? y - 7u : y), cl, color, bg, 1);
            }
        }
        return;
    }
    if (ui.scope_cursor_mode == SCOPE_CURSOR_TIME) {
        for (uint8_t i = 0; i < 2u; ++i) {
            uint16_t x = (uint16_t)(gx + 1u + (uint32_t)scope_cursor_x[i] * (gw - 3u) / 255u);
            uint16_t color = i == ui.scope_cursor_sel ? C_TEXT : C_MUTED;
            lcd_rect(x, (uint16_t)(gy + 1u), 1, (uint16_t)(gh - 2u), color);
            const char *cl;
            if (scope_fft_src == 4u) {
                cl = i ? "DB2" : "DB1";
            } else if (scope_fft_src == 1u || scope_fft_src == 2u) {
                cl = i ? "F2" : "F1";
            } else {
                cl = i ? "T2" : "T1";
            }
            lcd_text((uint16_t)(x > 8u ? x - 7u : x), (uint16_t)(gy + 3u), cl, color, bg, 1);
        }
    } else if (ui.scope_cursor_mode == SCOPE_CURSOR_LEVEL) {
        uint16_t half_h = (uint16_t)(gh / 2u);
        for (uint8_t i = 0; i < 2u; ++i) {
            uint16_t y;
            if (scope_fft_src == 4u) {
                uint16_t base = (i == 0u) ? gy : (uint16_t)(gy + half_h);
                y = (uint16_t)(base + 1u + (uint32_t)scope_cursor_y[i] * (half_h - 3u) / 255u);
            } else {
                y = (uint16_t)(gy + 1u + (uint32_t)scope_cursor_y[i] * (gh - 3u) / 255u);
            }
            uint16_t color = i == ui.scope_cursor_sel ? C_TEXT : C_MUTED;
            lcd_rect((uint16_t)(gx + 1u), y, (uint16_t)(gw - 2u), 1, color);
            const char *cl = (scope_fft_src == 4u) ? (i ? "P2" : "P1") : (i ? "Y2" : "Y1");
            lcd_text((uint16_t)(gx + 4u), (uint16_t)(y > 8u ? y - 7u : y), cl, color, bg, 1);
        }
    }
}

static scope_trace_cache_t *scope_trace_prepare(uint8_t ch2,
                                                int16_t x0,
                                                int16_t center,
                                                int16_t amp,
                                                uint16_t width,
                                                int16_t min_y,
                                                int16_t max_y) {
    scope_trace_cache_t *cache = &scope_trace_cache[ch2 ? 1u : 0u];
    if (cache->valid &&
        cache->ch2 == ch2 &&
        cache->timebase == ui.scope_timebase &&
        cache->phase == ui.scope_phase &&
        cache->frame_id == scope_frame_id &&
        cache->width == width &&
        cache->x0 == x0 &&
        cache->center == center &&
        cache->amp == amp &&
        cache->min_y == min_y &&
        cache->max_y == max_y) {
        return cache;
    }

    uint8_t count = 0;
    for (uint16_t x = 0; x <= width && count < SCOPE_TRACE_MAX_POINTS; x = (uint16_t)(x + SCOPE_TRACE_STEP)) {
        cache->y[count++] = scope_sample_y(x, ch2, center, amp, width, min_y, max_y);
        if ((uint16_t)(x + SCOPE_TRACE_STEP) < x) {
            break;
        }
    }

    cache->valid = 1;
    cache->ch2 = ch2;
    cache->timebase = ui.scope_timebase;
    cache->count = count;
    cache->phase = ui.scope_phase;
    cache->frame_id = scope_frame_id;
    cache->width = width;
    cache->x0 = x0;
    cache->center = center;
    cache->amp = amp;
    cache->min_y = min_y;
    cache->max_y = max_y;
    return cache;
}

static void draw_scope_slow_roll_trace(uint8_t ch,
                                       int16_t x0,
                                       uint16_t width,
                                       int16_t center,
                                       int16_t amp,
                                       uint16_t gy,
                                       uint16_t gh,
                                       uint16_t color) {
    if (ch >= 2u || !scope_ch_enabled[ch] || !scope_slow_roll_count) {
        return;
    }

    if (ch == 0 && (scope_hide_traces == 1 || scope_hide_traces == 3)) {
        return;
    }
    if (ch == 1 && (scope_hide_traces == 2 || scope_hide_traces == 3)) {
        return;
    }

    uint16_t count = scope_slow_roll_count;
    int16_t prev_x = 0;
    int16_t prev_y = 0;
    uint8_t have_prev = 0;

    for (uint16_t i = 0; i < count; ++i) {
        int16_t display_i = (int16_t)i + scope_roll_display_offset;
        int16_t x;
        int16_t y = scope_raw_to_y(ch, scope_slow_roll_raw_at(ch, i), center, amp, gy, gh);

        if (display_i < 0 || display_i >= (int16_t)SCOPE_SLOW_ROLL_MAX_POINTS) {
            have_prev = 0;
            continue;
        }
        x = (int16_t)(x0 + ((uint32_t)(uint16_t)display_i * width) / (SCOPE_SLOW_ROLL_MAX_POINTS - 1u));
        if (!have_prev) {
            lcd_rect((uint16_t)x, (uint16_t)y, 2, 2, color);
            prev_x = x;
            prev_y = y;
            have_prev = 1;
            continue;
        }
        lcd_line(prev_x, prev_y, x, y, color);
        if (!ch) {
            lcd_line(prev_x, (int16_t)(prev_y + 1), x, (int16_t)(y + 1), color);
        }
        prev_x = x;
        prev_y = y;
    }
}

static void draw_scope_trace(uint16_t color,
                             uint8_t ch2,
                             int16_t x0,
                             int16_t center,
                             int16_t amp,
                             uint16_t width,
                             uint16_t gy,
                             uint16_t gh) {
    scope_trace_cache_t *trace;

    if (!scope_ch_enabled[ch2 ? 1u : 0u]) {
        return;
    }
    trace = scope_trace_prepare(ch2,
                                x0,
                                center,
                                amp,
                                width,
                                (int16_t)(gy + 1u),
                                (int16_t)(gy + gh - 2u));
    if (trace->count < 2u) {
        return;
    }

    if (!ch2 && (scope_hide_traces == 1 || scope_hide_traces == 3)) {
        return; 
    }
    if (ch2 && (scope_hide_traces == 2 || scope_hide_traces == 3)) {
        return; 
    }

    int16_t prev_x = x0;
    int16_t prev_y = trace->y[0];
    uint16_t i = SCOPE_TRACE_STEP;
    for (uint8_t point = 1; point < trace->count; ++point, i = (uint16_t)(i + SCOPE_TRACE_STEP)) {
        int16_t x = (int16_t)(x0 + i);
        int16_t y = trace->y[point];
        lcd_line(prev_x, prev_y, x, y, color);
        if (!ch2) {
            lcd_line(prev_x, (int16_t)(prev_y + 1), x, (int16_t)(y + 1), color);
        }
        prev_x = x;
        prev_y = y;
    }
}

static void draw_scope_chrome_live(void) {
    uint16_t gx = 10;
    uint16_t gy = 55;
    uint16_t gw = 300;
    uint16_t gh = 124;
    uint16_t grid_bg = RGB565(6, 12, 16);


    lcd_rect(0, 55, LCD_WIDTH, 124, C_BG);
    lcd_rect(gx, gy, gw, gh, grid_bg);
    lcd_frame(gx, gy, gw, gh, C_GRID);
    for (uint8_t div = 1; div < SCOPE_X_DIVS; ++div) {
        uint16_t x = (uint16_t)(gx + ((uint32_t)gw * div) / SCOPE_X_DIVS);
        lcd_rect(x, (uint16_t)(gy + 1u), 1, (uint16_t)(gh - 2u), C_GRID);
    }
    for (uint8_t div = 1; div < SCOPE_Y_DIVS; ++div) {
        uint16_t y = (uint16_t)(gy + ((uint32_t)gh * div) / SCOPE_Y_DIVS);
        lcd_rect((uint16_t)(gx + 1u), y, (uint16_t)(gw - 2u), 1, C_GRID);
    }
    lcd_rect((uint16_t)(gx + ((uint32_t)gw * 6u) / SCOPE_X_DIVS), (uint16_t)(gy + 1u), 2, (uint16_t)(gh - 2u), RGB565(67, 85, 95));
    lcd_rect((uint16_t)(gx + 1u), (uint16_t)(gy + ((uint32_t)gh * 4u) / SCOPE_Y_DIVS), (uint16_t)(gw - 2u), 2, RGB565(67, 85, 95));

    if (scope_frame_valid || !scope_hw_enabled()) {
        if (ui.scope_display == SCOPE_DISPLAY_XY) {
            draw_scope_xy(gx, gy, gw, gh, C_SCOPE);
        } else {
            int16_t plot_x0 = (int16_t)(gx + 1u);
            uint16_t plot_w = (uint16_t)(gw - 3u);
            int16_t ch1_center = scope_channel_center(91, 0);
            int16_t ch2_center = scope_channel_center(111, 1);
            if (scope_slow_roll_active()) {
                draw_scope_slow_roll_trace(0, plot_x0, plot_w, ch1_center, 48, gy, gh, C_CH1);
                draw_scope_slow_roll_trace(1, plot_x0, plot_w, ch2_center, 48, gy, gh, C_CH2);
            } else {
                draw_scope_afterglow_trace(0, plot_x0, plot_w, C_CH1);
                draw_scope_afterglow_trace(1, plot_x0, plot_w, C_CH2);
                draw_scope_trace(C_CH1, 0, plot_x0, ch1_center, 48, plot_w, gy, gh);
                draw_scope_trace(C_CH2, 1, plot_x0, ch2_center, 48, plot_w, gy, gh);
            }
            draw_scope_channel_markers(gx, gy, gh, ch1_center, ch2_center, grid_bg);
        }
        if (scope_fft_src != 4u) {
            draw_scope_trigger_line(gx, gy, gw, gh, grid_bg);
        }
        draw_scope_cursors(gx, gy, gw, gh, grid_bg);
        draw_scope_cursor_readout(gx, gy, gw, gh, grid_bg);
        draw_scope_hpos_indicator(gx, gy, gw, gh, grid_bg);
        draw_scope_measure_readout((uint16_t)(gx + 5u), gy, (uint16_t)(gw - 10u), gh, grid_bg);
    } else {
        lcd_text_center(gx, 103, gw, scope_hw_ready() ? "WAIT" : "FPGA", C_MUTED, grid_bg, 2);
    }

    draw_scope_channel_headers(18, 262, 61, grid_bg);

    lcd_rect(0, 180, LCD_WIDTH, 19, C_BG);
    draw_scope_scale_status(182, C_BG);
}

void draw_scope(void) {
    lcd_rect(0, Y_BODY, LCD_WIDTH, H_BODY, C_BG);
    draw_scope_chrome_live();
}

void draw_scope_immersive(void) {
    const uint16_t grid_bg = RGB565(4, 8, 11);
    uint16_t gx = 8;
    uint16_t gy = 28;
    uint16_t gw = 304;
    uint16_t gh = 190;

    lcd_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, grid_bg);
    draw_micro_status(6, 6, grid_bg);
    draw_battery_status_overlay(grid_bg);


    lcd_frame(gx, gy, gw, gh, C_GRID);
    for (uint8_t div = 1; div < SCOPE_X_DIVS; ++div) {
        uint16_t x = (uint16_t)(gx + ((uint32_t)gw * div) / SCOPE_X_DIVS);
        lcd_rect(x, (uint16_t)(gy + 1u), 1, (uint16_t)(gh - 2u), C_GRID);
    }
    for (uint8_t div = 1; div < SCOPE_Y_DIVS; ++div) {
        uint16_t y = (uint16_t)(gy + ((uint32_t)gh * div) / SCOPE_Y_DIVS);
        lcd_rect((uint16_t)(gx + 1u), y, (uint16_t)(gw - 2u), 1, C_GRID);
    }
    lcd_rect((uint16_t)(gx + ((uint32_t)gw * 6u) / SCOPE_X_DIVS), (uint16_t)(gy + 1u), 2, (uint16_t)(gh - 2u), RGB565(67, 85, 95));
    lcd_rect((uint16_t)(gx + 1u), (uint16_t)(gy + ((uint32_t)gh * 4u) / SCOPE_Y_DIVS), (uint16_t)(gw - 2u), 2, RGB565(67, 85, 95));

    if (scope_frame_valid || !scope_hw_enabled() || scope_fft_src == 4u) {
        if (ui.scope_display == SCOPE_DISPLAY_XY) {
            draw_scope_xy(gx, gy, gw, gh, C_SCOPE);
        } else {
            int16_t plot_x0 = (int16_t)(gx + 1u);
            uint16_t plot_w = (uint16_t)(gw - 3u);
            int16_t ch1_center = scope_channel_center((int16_t)(gy + gh / 2u - 28u), 0);
            int16_t ch2_center = scope_channel_center((int16_t)(gy + gh / 2u + 28u), 1);
            if (scope_slow_roll_active()) {
                draw_scope_slow_roll_trace(0, plot_x0, plot_w, ch1_center, 64, gy, gh, C_CH1);
                draw_scope_slow_roll_trace(1, plot_x0, plot_w, ch2_center, 64, gy, gh, C_CH2);
            } else if (scope_fft_src == 4u) {
                ui_draw_bode(gx, gy, gw, gh);
            } else {
                draw_scope_afterglow_trace(0, plot_x0, plot_w, C_CH1);
                draw_scope_afterglow_trace(1, plot_x0, plot_w, C_CH2);
                draw_scope_trace(C_CH1, 0, plot_x0, ch1_center, 64, plot_w, gy, gh);
                draw_scope_trace(C_CH2, 1, plot_x0, ch2_center, 64, plot_w, gy, gh);
            }
            if (scope_fft_src != 4u) {
                ui_draw_math_waveform(gx, gy, gw, gh);
                ui_draw_fft_spectrum(gx, gy, gw, gh);
                draw_scope_channel_markers(gx, gy, gh, ch1_center, ch2_center, grid_bg);
                draw_scope_trigger_line(gx, gy, gw, gh, grid_bg);
            }
        }
        draw_scope_cursors(gx, gy, gw, gh, grid_bg);
        draw_scope_cursor_readout(gx, gy, gw, gh, grid_bg);
        draw_scope_hpos_indicator(gx, gy, gw, gh, grid_bg);
        draw_scope_measure_readout((uint16_t)(gx + 6u), gy, (uint16_t)(gw - 12u), gh, grid_bg);
    } else {
        lcd_text_center(gx, (uint16_t)(gy + 82u), gw, scope_hw_ready() ? "WAIT" : "FPGA", C_MUTED, grid_bg, 2);
    }

    draw_scope_scale_status(220, grid_bg);
    ui_draw_math_menu();
}

void ui_draw_scope_frame_scene(void) {
    if (ui.mode != UI_MODE_SCOPE) {
        ui_draw_mode_content_scene();
    } else if (ui.chrome_visible) {
        draw_scope_chrome_live();
    } else {
        draw_scope_immersive();
    }
}
