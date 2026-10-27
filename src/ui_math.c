// MATH channel, FFT spectrum and the Bode sweep.
#include "ui_internal.h"

static const uint8_t math_menu_order[] = {
    MENU_ITEM_PLOT,
    MENU_ITEM_FFT_WINDOW,
    MENU_ITEM_FFT_DISPLAY,
    MENU_ITEM_MATH_MODE,
    MENU_ITEM_MATH_OP,
    MENU_ITEM_HIDE_TRACES
};

static const uint8_t bode_menu_order[] = {
    MENU_ITEM_PLOT,
    MENU_ITEM_BODE_START,
    MENU_ITEM_BODE_STOP,
    MENU_ITEM_BODE_STEPS,
    MENU_ITEM_BODE_SWEEP
};
uint8_t ui_math_menu_visible = 0; // 0 = Hidden, 1 = Displayed on Screen
uint8_t scope_math_selected = 0; // 0=MODE, 1=MATH OP, 2=FFT DISPLAY/XY, 3=WINDOW, 4=CLEAR HISTORY, 5=HIDE TRACES
uint8_t scope_math_mode = 0; // 0 = OFF, 1 = ON
uint8_t scope_math_op = 0; // 0 = A+B, 1 = A-B, 2 = B-A
uint8_t scope_fft_src = SCOPE_FFT_OFF;   // what the MATH menu shows: scope_fft_src_t
uint8_t scope_fft_window = 0;  // 0 = HANN, 1 = HAMMING, 2 = BLACKMAN, 3 = RECTANGLE
uint8_t scope_fft_display = 0; // 0 = NORMAL, 1 = AVERAGING, 2 = MAX HOLD
// Static array to preserve history across frames for display processing
static float fft_history[FFT_SIZE / 2] = {0.0f};
static uint16_t fft_history_frame;    // scope_frame_id the FFT average / max-hold last consumed
static float fft_input_buffer[FFT_SIZE];
static float fft_output_buffer[FFT_SIZE / 2];
uint32_t bode_start_hz = 100u;
uint32_t bode_stop_hz = 100000u;
uint8_t bode_steps = 40u;
uint8_t bode_start_unit = 0;
uint8_t bode_stop_unit = 1;   // kHz: matches the 100 kHz default
static uint8_t bode_current_step = 0;
static uint8_t bode_is_sweeping = 0;
uint8_t bode_cursor_sub = 0;  // 0=F (freq), 1=DB, 2=DEG
static float bode_gain_db[BODE_MAX_STEPS];
static float bode_phase_deg[BODE_MAX_STEPS];
static uint8_t bode_dwell_frames = 0;
static uint8_t bode_retry_frames = 0;
static uint32_t bode_step_freq_hz = 0;
uint8_t bode_siggen_active = 0;
uint8_t scope_fft_src_menu_saved = SCOPE_FFT_OFF;

uint8_t bode_clamp_steps(uint32_t steps) {
    if (steps < SETTINGS_BODE_MIN_STEPS) return SETTINGS_BODE_MIN_STEPS;
    if (steps > BODE_MAX_STEPS) return BODE_MAX_STEPS;
    return (uint8_t)steps;
}
static bode_saved_state_t bode_saved;

static void math_menu_step_selected(int8_t dir) {
    uint8_t rows;
    
    if (scope_fft_src == SCOPE_FFT_BODE) {
        rows = sizeof(bode_menu_order) / sizeof(bode_menu_order[0]);
    } else {
        rows = sizeof(math_menu_order) / sizeof(math_menu_order[0]);
    }

    if (dir > 0) {
        scope_math_selected = (scope_math_selected + 1) % rows;
    } else {
        if (scope_math_selected == 0) {
            scope_math_selected = rows - 1;
        } else {
            scope_math_selected--;
        }
    }
}

// Menu text: the 5x7 scope font in English (unchanged layout), the 7x13
// UTF-8 font for the other languages. `y` is the top of the 14 px row.
static void menu_text(uint16_t x, uint16_t y, const char *text, uint16_t fg, uint16_t bg) {
    if (i18n_language() == LANG_EN) {
        lcd_text(x, (uint16_t)(y + 3u), text, fg, bg, 1);
    } else {
        lcd_utf8(x, y, &font_s, text, fg, bg);
    }
}

void ui_draw_math_menu(void) {
    if (!ui_math_menu_visible) {
        return;
    }

    const char *math_status_text[] = { tr(STR_MM_OFF), tr(STR_MM_ON) };
    const char *math_op_text[]     = { "CH1 + CH2", "CH1 - CH2", "CH2 - CH1" };
    const char *fft_status_text[]  = { tr(STR_MM_OFF), "FFT CH1", "FFT CH2", tr(STR_MM_XY), tr(STR_MM_BODE) };
    const char *fft_window_text[]  = { "HANN", "HAMMING", "BLACKMAN", "RECTANGLE" };
    const char *fft_display_text[] = { tr(STR_MM_NORMAL), tr(STR_MM_AVERAGING), tr(STR_MM_MAX_HOLD) };
    const char *hide_traces_text[] = { tr(STR_MM_NONE), "CH1", "CH2", tr(STR_MM_ALL) };

    const uint8_t *menu;
    uint8_t rows;

    uint16_t box_x = 50;
    uint16_t box_y = 60;
    uint16_t box_w = 220;
    uint16_t row_y;
    uint16_t color_bg;
    uint16_t color_fg;

    if (scope_fft_src == SCOPE_FFT_BODE) {
        menu = bode_menu_order;
        rows = sizeof(bode_menu_order) / sizeof(bode_menu_order[0]);
    } else {
        menu = math_menu_order;
        rows = sizeof(math_menu_order) / sizeof(math_menu_order[0]);
    }

    uint16_t box_h = (uint16_t)(36u + rows * 18u);

    // Draw menu background and frame
    lcd_rect(box_x, box_y, box_w, box_h, RGB565(30, 30, 45));
    lcd_frame(box_x, box_y, box_w, box_h, RGB565(255, 165, 0));

    menu_text(box_x + 10, (uint16_t)(box_y + 5u), tr(STR_MM_TITLE), RGB565(255, 255, 255), RGB565(30, 30, 45));
    lcd_rect(box_x + 10, box_y + 20, box_w - 20, 1, RGB565(100, 100, 100));

    row_y = box_y + 26;

    for (uint8_t row = 0; row < rows; row++) {
        uint8_t item = menu[row];

        color_bg = (scope_math_selected == row) ? RGB565(0, 120, 240) : RGB565(30, 30, 45);
        color_fg = RGB565(255, 255, 255);

        lcd_rect(box_x + 8, row_y, box_w - 16, 14, color_bg);

        switch (item) {
            case MENU_ITEM_PLOT:
                menu_text(box_x + 12, row_y, tr(STR_MM_PLOT), color_fg, color_bg);
                menu_text(box_x + 110, row_y, fft_status_text[scope_fft_src], color_fg, color_bg);
                break;

            case MENU_ITEM_FFT_WINDOW:
                if (!scope_fft_is_spectrum()) color_fg = RGB565(120, 120, 120);
                menu_text(box_x + 12, row_y, tr(STR_MM_FFT_WINDOW), color_fg, color_bg);
                lcd_text(box_x + 110, row_y + 3, fft_window_text[scope_fft_window], color_fg, color_bg, 1);
                break;

            case MENU_ITEM_FFT_DISPLAY:
                if (!scope_fft_is_spectrum()) color_fg = RGB565(120, 120, 120);
                menu_text(box_x + 12, row_y, tr(STR_MM_FFT_DISPLAY), color_fg, color_bg);
                menu_text(box_x + 110, row_y, fft_display_text[scope_fft_display], color_fg, color_bg);
                break;

            case MENU_ITEM_MATH_MODE:
                menu_text(box_x + 12, row_y, tr(STR_MM_MATH), color_fg, color_bg);
                menu_text(box_x + 110, row_y, math_status_text[scope_math_mode], color_fg, color_bg);
                break;

            case MENU_ITEM_MATH_OP:
                if (!scope_math_mode) color_fg = RGB565(120, 120, 120);
                menu_text(box_x + 12, row_y, tr(STR_MM_OP), color_fg, color_bg);
                lcd_text(box_x + 110, row_y + 3, math_op_text[scope_math_op], color_fg, color_bg, 1);
                break;

            case MENU_ITEM_HIDE_TRACES:
                menu_text(box_x + 12, row_y, tr(STR_MM_HIDE), color_fg, color_bg);
                menu_text(box_x + 110, row_y, hide_traces_text[scope_hide_traces], color_fg, color_bg);
                break;

            case MENU_ITEM_BODE_START:
                menu_text(box_x + 12, row_y, tr(STR_MM_START), color_fg, color_bg);
                {
                    uint16_t bstart_display = (uint16_t)freq_clamp_display(bode_start_hz, bode_start_unit);
                    char start_digits[5];
                    start_digits[0] = (char)('0' + ((bstart_display / 1000u) % 10u));
                    start_digits[1] = (char)('0' + ((bstart_display / 100u) % 10u));
                    start_digits[2] = (char)('0' + ((bstart_display / 10u) % 10u));
                    start_digits[3] = (char)('0' + (bstart_display % 10u));
                    start_digits[4] = '\0';

                    uint8_t bstart_edit = (uint8_t)(ui_edit_digit_active && scope_math_selected == row);
                    if (bstart_edit) {
                        for (uint8_t d = 0; d < 4u; ++d) {
                            uint16_t dx = (uint16_t)(box_x + 110 + (d * 6));
                            char d_str[2] = { start_digits[d], '\0' };
                            if (d == ui_edit_digit_index) {
                                lcd_rect(dx, (uint16_t)(row_y + 2), 6, 10, RGB565(255, 255, 255));
                                lcd_text(dx, row_y + 3, d_str, RGB565(0, 120, 240), RGB565(255, 255, 255), 1);
                            } else {
                                lcd_text(dx, row_y + 3, d_str, color_fg, color_bg, 1);
                            }
                        }
                    } else {
                        lcd_text(box_x + 110, row_y + 3, start_digits, color_fg, color_bg, 1);
                    }
                    {
                        uint16_t ux = (uint16_t)(box_x + 110 + (4 * 6) + 2);
                        uint8_t uselected = (uint8_t)(bstart_edit && ui_edit_digit_index == 4u);
                        static const char * const bsun[] = {"Hz", "kHz", "MHz"};
                        uint8_t bsun_idx = bode_start_unit < 3u ? bode_start_unit : 0;
                        lcd_text(ux, row_y + 3, bsun[bsun_idx], uselected ? RGB565(0, 120, 240) : color_fg, uselected ? RGB565(255, 255, 255) : color_bg, 1);
                        if (uselected) {
                            lcd_rect(ux, (uint16_t)(row_y + 11), (uint16_t)(bsun_idx == 0u ? 10u : 16u), 2, RGB565(255, 255, 255));
                        }
                    }
                }
                break;

            case MENU_ITEM_BODE_STOP:
                menu_text(box_x + 12, row_y, tr(STR_MM_STOP), color_fg, color_bg);
                {
                    uint16_t bstop_display = (uint16_t)freq_clamp_display(bode_stop_hz, bode_stop_unit);
                    char stop_digits[5];
                    stop_digits[0] = (char)('0' + ((bstop_display / 1000u) % 10u));
                    stop_digits[1] = (char)('0' + ((bstop_display / 100u) % 10u));
                    stop_digits[2] = (char)('0' + ((bstop_display / 10u) % 10u));
                    stop_digits[3] = (char)('0' + (bstop_display % 10u));
                    stop_digits[4] = '\0';

                    uint8_t bstop_edit = (uint8_t)(ui_edit_digit_active && scope_math_selected == row);
                    if (bstop_edit) {
                        for (uint8_t d = 0; d < 4u; ++d) {
                            uint16_t dx = (uint16_t)(box_x + 110 + (d * 6));
                            char d_str[2] = { stop_digits[d], '\0' };
                            if (d == ui_edit_digit_index) {
                                lcd_rect(dx, (uint16_t)(row_y + 2), 6, 10, RGB565(255, 255, 255));
                                lcd_text(dx, row_y + 3, d_str, RGB565(0, 120, 240), RGB565(255, 255, 255), 1);
                            } else {
                                lcd_text(dx, row_y + 3, d_str, color_fg, color_bg, 1);
                            }
                        }
                    } else {
                        lcd_text(box_x + 110, row_y + 3, stop_digits, color_fg, color_bg, 1);
                    }
                    {
                        uint16_t ux = (uint16_t)(box_x + 110 + (4 * 6) + 2);
                        uint8_t uselected = (uint8_t)(bstop_edit && ui_edit_digit_index == 4u);
                        static const char * const bsun[] = {"Hz", "kHz", "MHz"};
                        uint8_t bsun_idx = bode_stop_unit < 3u ? bode_stop_unit : 0;
                        lcd_text(ux, row_y + 3, bsun[bsun_idx], uselected ? RGB565(0, 120, 240) : color_fg, uselected ? RGB565(255, 255, 255) : color_bg, 1);
                        if (uselected) {
                            lcd_rect(ux, (uint16_t)(row_y + 11), (uint16_t)(bsun_idx == 0u ? 10u : 16u), 2, RGB565(255, 255, 255));
                        }
                    }
                }
                break;

            case MENU_ITEM_BODE_STEPS:
                menu_text(box_x + 12, row_y, tr(STR_MM_STEPS), color_fg, color_bg);
                {
                    char steps_digits[5];
                    steps_digits[0] = (char)('0' + ((bode_steps / 1000) % 10));
                    steps_digits[1] = (char)('0' + ((bode_steps / 100) % 10));
                    steps_digits[2] = (char)('0' + ((bode_steps / 10) % 10));
                    steps_digits[3] = (char)('0' + (bode_steps % 10));
                    steps_digits[4] = '\0';

                    if (ui_edit_digit_active && scope_math_selected == row) {
                        for (uint8_t d = 0; d < 4u; ++d) {
                            uint16_t dx = (uint16_t)(box_x + 110 + (d * 6));
                            char d_str[2] = { steps_digits[d], '\0' };
                            if (d == ui_edit_digit_index) {
                                lcd_rect(dx, (uint16_t)(row_y + 2), 6, 10, RGB565(255, 255, 255));
                                lcd_text(dx, row_y + 3, d_str, RGB565(0, 120, 240), RGB565(255, 255, 255), 1);
                            } else {
                                lcd_text(dx, row_y + 3, d_str, color_fg, color_bg, 1);
                            }
                        }
                    } else {
                        lcd_text(box_x + 110, row_y + 3, steps_digits, color_fg, color_bg, 1);
                    }
                }
                break;

            case MENU_ITEM_BODE_SWEEP:
                menu_text(box_x + 12, row_y, tr(STR_MM_SWEEP), color_fg, color_bg);
                menu_text(box_x + 110, row_y, tr(bode_is_sweeping ? STR_MM_RUNNING : STR_MM_RESWEEP), color_fg, color_bg);
                break;
        }
        row_y += 18u;
    }
}


void ui_draw_fft_spectrum(uint16_t gx, uint16_t gy, uint16_t gw, uint16_t gh) {
    if (!scope_fft_is_spectrum()) {
        return;
    }
    if (ui.scope_display != SCOPE_DISPLAY_YT || scope_slow_roll_active() || !scope_frame_valid) {
        return;
    }

    uint8_t target_ch = (uint8_t)(scope_fft_src - 1u);
    if (target_ch >= 2u || !scope_ch_enabled[target_ch]) {
        return;
    }

    uint16_t visible_samples = scope_visible_sample_count();
    if (visible_samples < 2u) {
        return;
    }
    if (visible_samples > SCOPE_SAMPLE_COUNT) {
        visible_samples = SCOPE_SAMPLE_COUNT;
    }

    uint16_t source_count = visible_samples < FFT_SIZE ? visible_samples : FFT_SIZE;
    uint16_t base = scope_capture_window_start();
    float sum = 0.0f;

    for (uint16_t i = 0; i < FFT_SIZE; ++i) {
        fft_input_buffer[i] = 0.0f;
    }

    for (uint16_t i = 0; i < source_count; ++i) {
        float sample_pos;
        uint16_t idx_low;
        uint16_t idx_high;
        float weight;
        float value;

        if (visible_samples <= FFT_SIZE) {
            sample_pos = (float)i;
        } else {
            sample_pos = ((float)i * (float)(visible_samples - 1u)) / (float)(FFT_SIZE - 1u);
        }
        idx_low = (uint16_t)sample_pos;
        idx_high = (uint16_t)(idx_low + 1u);
        if (idx_high >= visible_samples) {
            idx_high = (uint16_t)(visible_samples - 1u);
        }
        weight = sample_pos - (float)idx_low;

        uint16_t sample_idx0 = (uint16_t)(base + idx_low);
        uint16_t sample_idx1 = (uint16_t)(base + idx_high);
        float v0 = (float)scope_raw_delta_mv(target_ch,
            scope_samples[(uint16_t)(sample_idx0 * 2u + target_ch)]);
        float v1 = (float)scope_raw_delta_mv(target_ch,
            scope_samples[(uint16_t)(sample_idx1 * 2u + target_ch)]);
        value = v0 + (v1 - v0) * weight;
        fft_input_buffer[i] = value;
        sum += value;
    }

    float mean = sum / (float)source_count;
    for (uint16_t i = 0; i < source_count; ++i) {
        fft_input_buffer[i] -= mean;
    }

    compute_fft(fft_input_buffer, fft_output_buffer, scope_fft_window);

    uint16_t num_bins = FFT_SIZE / 2u;
    uint16_t peak_bin = 1u;
    float max_amplitude = 0.0f;
    // Average / max-hold advance once per captured frame, not per redraw
    // (key presses and menu updates redraw the same frame).
    uint8_t fresh = (uint8_t)(scope_frame_id != fft_history_frame);
    fft_history_frame = scope_frame_id;
    for (uint16_t i = 1u; i < num_bins; ++i) {
        if (scope_fft_display == 1u) {
            if (fresh) {
                fft_history[i] = (0.25f * fft_output_buffer[i]) + (0.75f * fft_history[i]);
            }
            fft_output_buffer[i] = fft_history[i];
        } else if (scope_fft_display == 2u) {
            if (fresh && fft_output_buffer[i] > fft_history[i]) {
                fft_history[i] = fft_output_buffer[i];
            }
            fft_output_buffer[i] = fft_history[i];
        } else {
            fft_history[i] = fft_output_buffer[i];
        }
        if (fft_output_buffer[i] > max_amplitude) {
            max_amplitude = fft_output_buffer[i];
            peak_bin = i;
        }
    }
    fft_history[0] = fft_output_buffer[0];
    if (max_amplitude <= 0.0f) {
        return;
    }

    float effective_sample_ns = (float)scope_sample_period_ns();
    if (visible_samples > FFT_SIZE) {
        effective_sample_ns *= (float)(visible_samples - 1u) / (float)(FFT_SIZE - 1u);
    }
    float sample_rate_hz = 1000000000.0f / effective_sample_ns;
    float f_max_hz = sample_rate_hz / 2.0f;
    float hz_per_bin = sample_rate_hz / (float)FFT_SIZE;

    uint16_t bar_color = RGB565(0, 180, 255);
    uint16_t axis_color = RGB565(150, 150, 150);
    uint16_t text_bg = RGB565(30, 30, 45);
    uint16_t y_bottom = (uint16_t)(gy + gh - 2u);
    uint16_t y_axis_top = (uint16_t)(gy + 2u);
    char freq_label[12];

    lcd_line(gx, y_axis_top, (uint16_t)(gx + gw), y_axis_top, axis_color);
    lcd_text(gx, (uint16_t)(y_axis_top + 4u), "0.0HZ", RGB565(180, 180, 180), text_bg, 1);

    scope_format_frequency_reading(freq_label, (uint32_t)(f_max_hz + 0.5f));
    uint16_t fw = lcd_text_width(freq_label, 1);
    lcd_text(gx + gw > fw ? (uint16_t)(gx + gw - fw) : gx,
             (uint16_t)(y_axis_top + 4u),
             freq_label,
             RGB565(180, 180, 180),
             text_bg,
             1);

    for (uint16_t i = 1u; i < num_bins; ++i) {
        uint16_t x_pos = (uint16_t)(gx + ((uint32_t)i * gw) / num_bins);
        int16_t bar_height = (int16_t)((fft_output_buffer[i] * (float)(gh - 8u)) / max_amplitude);
        if (bar_height > (int16_t)(gh - 6u)) {
            bar_height = (int16_t)(gh - 6u);
        }
        if (bar_height > 1) {
            lcd_line(x_pos, y_bottom, x_pos, (uint16_t)(y_bottom - bar_height), bar_color);
        }
    }

    scope_format_frequency_reading(freq_label, (uint32_t)((float)peak_bin * hz_per_bin + 0.5f));
    lcd_text((uint16_t)(gx + gw / 2u - 30u),
             (uint16_t)(y_axis_top + 4u),
             "PK",
             RGB565(255, 255, 0),
             text_bg,
             1);
    lcd_text((uint16_t)(gx + gw / 2u - 12u),
             (uint16_t)(y_axis_top + 4u),
             freq_label,
             RGB565(255, 255, 0),
             text_bg,
             1);
}

float fast_ln(float x) {
    int8_t exp = 0;

    if (x <= 0.0f) {
        return -20.0f;
    }
    while (x >= 2.0f) {
        x *= 0.5f;
        ++exp;
    }
    while (x < 1.0f) {
        x *= 2.0f;
        --exp;
    }
    float y = (x - 1.0f) / (x + 1.0f);
    float y2 = y * y;
    float term = y;
    float sum = term;
    term *= y2;
    sum += term * 0.33333333f;
    term *= y2;
    sum += term * 0.2f;
    term *= y2;
    sum += term * 0.14285714f;
    term *= y2;
    sum += term * 0.11111111f;
    return 2.0f * sum + (float)exp * 0.69314718f;
}

float fast_exp(float x) {
    int8_t power = 0;

    while (x > 0.34657359f) {
        x -= 0.69314718f;
        ++power;
    }
    while (x < -0.34657359f) {
        x += 0.69314718f;
        --power;
    }

    float x2 = x * x;
    float result = 1.0f + x + x2 * 0.5f + x2 * x * 0.16666667f +
                   x2 * x2 * 0.04166667f + x2 * x2 * x * 0.00833333f;
    while (power > 0) {
        result *= 2.0f;
        --power;
    }
    while (power < 0) {
        result *= 0.5f;
        ++power;
    }
    return result;
}

static float bode_gain_db_from_ratio(float mag_out, float mag_in) {
    if (mag_in <= 0.0f || mag_out <= 0.0f) {
        return -120.0f;
    }
    return 8.6858896f * fast_ln(mag_out / mag_in);
}

static float bode_wrap_deg(float deg) {
    while (deg > 180.0f) {
        deg -= 360.0f;
    }
    while (deg < -180.0f) {
        deg += 360.0f;
    }
    return deg;
}

uint32_t bode_step_freq_for(uint8_t step, uint8_t total_steps) {
    uint32_t start = bode_start_hz;
    uint32_t stop = bode_stop_hz;
    if (total_steps <= 1u) {
        return start ? start : 1u;
    }
    if (start == 0u) {
        start = 1u;
    }
    if (stop == 0u) {
        stop = 1u;
    }
    if (step >= total_steps) {
        step = (uint8_t)(total_steps - 1u);
    }

    return log_interpolate_u32(start, stop,
                               (float)step / (float)(total_steps - 1u));
}

static uint8_t bode_auto_timebase(uint32_t freq_hz) {
    uint64_t min_screen_ns;

    if (freq_hz < 1u) {
        freq_hz = 1u;
    }
    min_screen_ns = 3000000000ull / freq_hz;
    for (uint8_t i = 0; i < SCOPE_TIMEBASE_COUNT; ++i) {
        uint64_t screen_ns = (uint64_t)scope_timebase_unit_ns[i] * SCOPE_X_DIVS * 10u;
        if (screen_ns >= min_screen_ns) {
            return i;
        }
    }
    return (uint8_t)(SCOPE_TIMEBASE_COUNT - 1u);
}

static void bode_restore_generator(void) {
    if (!bode_siggen_active) {
        return;
    }
    bode_siggen_active = 0;
    if (gen_running) {
        gen_apply();
    } else {
        siggen_shutdown();
        gen_output_applied = 0;
    }
}

void bode_shutdown(uint8_t restore_scope_hw) {
    bode_restore_generator();
    bode_is_sweeping = 0;
    if (!bode_saved.valid) {
        return;
    }

    ui.scope_timebase = bode_saved.scope_timebase;
    ui.scope_trigger_source = bode_saved.trigger_source;
    ui.scope_trigger_mode = bode_saved.trigger_mode;
    scope_ch_enabled[0] = bode_saved.ch_enabled[0];
    scope_ch_enabled[1] = bode_saved.ch_enabled[1];
    scope_hide_traces = bode_saved.hide_traces;
    bode_saved.valid = 0;

    if (restore_scope_hw && ui.mode == UI_MODE_SCOPE) {
        scope_apply_settings_keep_frame(0);
    }
}

static void bode_apply_step_freq(void) {
    uint32_t freq = bode_step_freq_for(bode_current_step, bode_steps);

    bode_step_freq_hz = freq;
    bode_dwell_frames = 0;
    bode_retry_frames = 0;
    ui.scope_timebase = bode_auto_timebase(freq);
    ui.scope_trigger_mode = SCOPE_TRIGGER_AUTO;
    ui.scope_trigger_source = 1;
    scope_ch_enabled[0] = 1;
    scope_ch_enabled[1] = 1;
    scope_apply_settings_keep_frame(0);
    siggen_configure(1u,
                     SIGGEN_WAVE_SINE,
                     freq,
                     50u,
                     ui_settings.siggen_amp_tenths_v);
    bode_siggen_active = 1;
}

void bode_begin_sweep(void) {
    uint16_t i;

    bode_steps = bode_clamp_steps(bode_steps);
    if (!bode_saved.valid) {
        bode_saved.valid = 1;
        bode_saved.scope_timebase = ui.scope_timebase;
        bode_saved.trigger_source = ui.scope_trigger_source;
        bode_saved.trigger_mode = ui.scope_trigger_mode;
        bode_saved.ch_enabled[0] = scope_ch_enabled[0];
        bode_saved.ch_enabled[1] = scope_ch_enabled[1];
        bode_saved.hide_traces = scope_hide_traces;
    }
    bode_restore_generator();
    bode_current_step = 0;
    bode_is_sweeping = 1;
    bode_dwell_frames = 0;
    bode_retry_frames = 0;
    scope_hide_traces = 3;
    for (i = 0; i < BODE_MAX_STEPS; ++i) {
        bode_gain_db[i] = 0.0f;
        bode_phase_deg[i] = 0.0f;
    }
    bode_apply_step_freq();
}

static void scope_fft_src_apply_from(uint8_t old_src, uint8_t new_src) {
    if (new_src == old_src) {
        return;
    }
    if (old_src == 4u) {
        bode_shutdown(1);
    }
    scope_fft_src = new_src;
    if (new_src == 4u) {
        if (scope_math_selected == 0u) {
            scope_math_selected = 1u;
        }
        bode_begin_sweep();
        bode_cursor_sub = 0;
        ui.scope_display = SCOPE_DISPLAY_YT;
    } else if (new_src == 3u) {
        ui.scope_display = SCOPE_DISPLAY_XY;
    } else {
        ui.scope_display = SCOPE_DISPLAY_YT;
    }
    scope_trace_invalidate();
}

static void bode_extract_channel(uint8_t target_ch, float *dst) {
    uint16_t visible_samples = scope_visible_sample_count();
    uint16_t source_count;
    uint16_t base;
    float sum = 0.0f;
    uint16_t i;

    if (visible_samples < 2u) {
        for (i = 0; i < FFT_SIZE; ++i) {
            dst[i] = 0.0f;
        }
        return;
    }
    if (visible_samples > SCOPE_SAMPLE_COUNT) {
        visible_samples = SCOPE_SAMPLE_COUNT;
    }

    source_count = visible_samples < FFT_SIZE ? visible_samples : FFT_SIZE;
    base = scope_capture_window_start();

    for (i = 0; i < FFT_SIZE; ++i) {
        dst[i] = 0.0f;
    }

    for (i = 0; i < source_count; ++i) {
        float sample_pos;
        uint16_t idx_low;
        uint16_t idx_high;
        float weight;
        float value;

        if (visible_samples <= FFT_SIZE) {
            sample_pos = (float)i;
        } else {
            sample_pos = ((float)i * (float)(visible_samples - 1u)) / (float)(FFT_SIZE - 1u);
        }
        idx_low = (uint16_t)sample_pos;
        idx_high = (uint16_t)(idx_low + 1u);
        if (idx_high >= visible_samples) {
            idx_high = (uint16_t)(visible_samples - 1u);
        }
        weight = sample_pos - (float)idx_low;

        {
            uint16_t sample_idx0 = (uint16_t)(base + idx_low);
            uint16_t sample_idx1 = (uint16_t)(base + idx_high);
            float v0 = (float)scope_raw_delta_mv(target_ch,
                scope_samples[(uint16_t)(sample_idx0 * 2u + target_ch)]);
            float v1 = (float)scope_raw_delta_mv(target_ch,
                scope_samples[(uint16_t)(sample_idx1 * 2u + target_ch)]);
            value = v0 + (v1 - v0) * weight;
        }
        dst[i] = value;
        sum += value;
    }

    {
        float mean = sum / (float)source_count;
        for (i = 0; i < source_count; ++i) {
            dst[i] -= mean;
        }
    }
}

static uint8_t bode_measure_step(uint8_t step) {
    float mag_ch1;
    float mag_ch2;
    float phase_ch1;
    float phase_ch2;
    float effective_sample_ns;
    float sample_rate_hz;
    float hz_per_bin;
    uint16_t bin;
    uint16_t visible_samples = scope_visible_sample_count();

    if (!scope_ch_enabled[0] || !scope_ch_enabled[1]) {
        return BODE_MEASURE_CHANNELS_OFF;
    }

    bode_extract_channel(0, fft_input_buffer);
    effective_sample_ns = (float)scope_sample_period_ns();
    if (visible_samples > FFT_SIZE) {
        effective_sample_ns *= (float)(visible_samples - 1u) / (float)(FFT_SIZE - 1u);
    }
    sample_rate_hz = 1000000000.0f / effective_sample_ns;
    hz_per_bin = sample_rate_hz / (float)FFT_SIZE;
    bin = (uint16_t)((float)bode_step_freq_hz / hz_per_bin + 0.5f);
    if (bin < 1u) {
        bin = 1u;
    }
    if (bin >= (uint16_t)(FFT_SIZE / 2u)) {
        bin = (uint16_t)((FFT_SIZE / 2u) - 1u);
    }

    compute_fft_bin(fft_input_buffer, scope_fft_window, bin, &mag_ch1, &phase_ch1);
    bode_extract_channel(1, fft_input_buffer);
    compute_fft_bin(fft_input_buffer, scope_fft_window, bin, &mag_ch2, &phase_ch2);

    // CH1 is the stimulus reference: below the FFT noise floor (about 15 uV
    // of amplitude) the ratio is meaningless. A silent CH2 is a real result.
    if (mag_ch1 < BODE_MIN_REF_MAG) {
        return BODE_MEASURE_NO_SIGNAL;
    }

    if (step < BODE_MAX_STEPS) {
        bode_gain_db[step] = bode_gain_db_from_ratio(mag_ch2, mag_ch1);
        bode_phase_deg[step] = bode_wrap_deg((phase_ch2 - phase_ch1) * 57.2957795f);
    }
    return BODE_MEASURE_OK;
}

uint8_t bode_result_count(void) {
    return bode_current_step < bode_steps ? bode_current_step : bode_steps;
}

uint8_t bode_result_running(void) {
    return bode_is_sweeping;
}

uint32_t bode_result_freq_hz(uint8_t step) {
    return bode_step_freq_for(step, bode_steps);
}

float bode_result_gain_db(uint8_t step) {
    return step < BODE_MAX_STEPS ? bode_gain_db[step] : 0.0f;
}

float bode_result_phase_deg(uint8_t step) {
    return step < BODE_MAX_STEPS ? bode_phase_deg[step] : 0.0f;
}

static void bode_finish(void) {
    bode_is_sweeping = 0;
    bode_restore_generator();
}

// One captured frame of the sweep. Returns 1 when it redrew the screen.
uint8_t bode_sweep_service(void) {
    if (scope_fft_src != SCOPE_FFT_BODE || !bode_is_sweeping) {
        return 0;
    }
    if (bode_current_step >= bode_steps) {
        bode_finish();
        return 0;
    }
    if (!scope_frame_valid) {
        return 0;
    }
    if (bode_dwell_frames < BODE_DWELL_FRAMES) {
        ++bode_dwell_frames;
        return 0;
    }
    switch (bode_measure_step(bode_current_step)) {
    case BODE_MEASURE_CHANNELS_OFF:
        bode_finish();   // needs both channels: stop rather than wait forever
        ui_render_scope_frame();
        return 1;
    case BODE_MEASURE_NO_SIGNAL:
        if (++bode_retry_frames < BODE_RETRY_FRAMES) {
            return 0;
        }
        if (bode_current_step < BODE_MAX_STEPS) {
            bode_gain_db[bode_current_step] = BODE_GAIN_FLOOR_DB;
            bode_phase_deg[bode_current_step] = 0.0f;
        }
        break;
    default:
        break;
    }
    bode_retry_frames = 0;

    ++bode_current_step;
    if (bode_current_step >= bode_steps) {
        bode_finish();
    } else {
        bode_apply_step_freq();
    }
    ui_render_scope_frame();
    return 1;
}

static int16_t bode_map_y(uint16_t y_top, uint16_t panel_h, float value, float min_v, float max_v) {
    float span = max_v - min_v;
    float norm;

    if (span <= 0.0f) {
        return (int16_t)(y_top + panel_h / 2u);
    }
    if (value < min_v) {
        value = min_v;
    } else if (value > max_v) {
        value = max_v;
    }
    norm = (value - min_v) / span;
    return (int16_t)(y_top + panel_h - 1u - (uint16_t)(norm * (float)(panel_h - 1u)));
}

void ui_draw_bode(uint16_t gx, uint16_t gy, uint16_t gw, uint16_t gh) {
    uint16_t mag_h;
    uint16_t phase_y;
    uint16_t phase_h;
    uint16_t axis_color = RGB565(150, 150, 150);
    uint16_t text_bg = RGB565(30, 30, 45);
    uint16_t mag_color = RGB565(0, 180, 255);
    uint16_t phase_color = RGB565(255, 180, 40);
    uint8_t completed;
    uint8_t steps = bode_clamp_steps(bode_steps);
    char label[16];
    uint16_t x_start;
    uint16_t x_end;
    uint8_t i;

    if (scope_fft_src != SCOPE_FFT_BODE || ui.scope_display != SCOPE_DISPLAY_YT) {
        return;
    }

    mag_h = (uint16_t)((gh - 10u) / 2u);
    phase_y = (uint16_t)(gy + mag_h + 6u);
    phase_h = (uint16_t)(gh - mag_h - 6u);
    completed = bode_is_sweeping ? (bode_current_step + 1u) : steps;
    if (completed > steps) {
        completed = steps;
    }

    x_start = gx;
    x_end = (uint16_t)(gx + gw);


    uint16_t mag_0db_y = (uint16_t)(gy + (mag_h / 4u));
    lcd_line(x_start, mag_0db_y, x_end, mag_0db_y, axis_color);
    lcd_line(x_start, (uint16_t)(gy + mag_h), x_end, (uint16_t)(gy + mag_h), axis_color);
    uint16_t phase_center_y = (uint16_t)(phase_y + (phase_h / 2u));
    lcd_line(x_start, phase_center_y, x_end, phase_center_y, axis_color);
    lcd_line(x_start, (uint16_t)(phase_y + phase_h), x_end, (uint16_t)(phase_y + phase_h), axis_color);
    lcd_text(gx, (uint16_t)(gy + 2u), "MAG", RGB565(180, 180, 180), text_bg, 1);
    lcd_text((uint16_t)(gx + gw - 46u), (uint16_t)(gy + 2u), "+20DB", RGB565(140, 140, 140), text_bg, 1);
    lcd_text((uint16_t)(gx + gw - 34u), (uint16_t)(mag_0db_y - 4u), "0DB", RGB565(140, 140, 140), text_bg, 1);
    lcd_text(gx, (uint16_t)(gy + mag_h - 5u), "-60", RGB565(140, 140, 140), text_bg, 1);
    lcd_text(gx, (uint16_t)(phase_y + 2u), "PHASE", RGB565(180, 180, 180), text_bg, 1);
    lcd_text((uint16_t)(gx + gw - 40u), (uint16_t)(phase_y + 2u), "+180", RGB565(140, 140, 140), text_bg, 1);
    lcd_text(gx, (uint16_t)(phase_center_y - 4u), "0", RGB565(140, 140, 140), text_bg, 1);
    lcd_text(gx, (uint16_t)(phase_y + phase_h - 10u), "-180", RGB565(140, 140, 140), text_bg, 1);

    scope_format_frequency_reading(label, bode_start_hz);
    lcd_text((uint16_t)(gx + 28u), (uint16_t)(gy + mag_h - 10u), label, RGB565(180, 180, 180), text_bg, 1);
    scope_format_frequency_reading(label, bode_stop_hz);
    lcd_text((uint16_t)(gx + gw - 56u), (uint16_t)(gy + mag_h - 10u), label, RGB565(180, 180, 180), text_bg, 1);
    // scope_format_frequency_reading(label, bode_start_hz);
    // lcd_text((uint16_t)(gx + 28u), (uint16_t)(phase_y + phase_h - 10u), label, RGB565(180, 180, 180), text_bg, 1);
    // scope_format_frequency_reading(label, bode_stop_hz);
    // lcd_text((uint16_t)(gx + gw - 56u), (uint16_t)(phase_y + phase_h - 10u), label, RGB565(180, 180, 180), text_bg, 1);

    for (i = 1; i < completed; ++i) {
        uint16_t x0 = (uint16_t)(gx + ((uint32_t)(i - 1u) * gw) / (uint32_t)(steps - 1u));
        uint16_t x1 = (uint16_t)(gx + ((uint32_t)i * gw) / (uint32_t)(steps - 1u));
        int16_t y0 = bode_map_y(gy, mag_h, bode_gain_db[i - 1u], -60.0f, 20.0f);
        int16_t y1 = bode_map_y(gy, mag_h, bode_gain_db[i], -60.0f, 20.0f);
        int16_t p0 = bode_map_y(phase_y, phase_h, bode_phase_deg[i - 1u], -180.0f, 180.0f);
        int16_t p1 = bode_map_y(phase_y, phase_h, bode_phase_deg[i], -180.0f, 180.0f);
        lcd_line(x0, (uint16_t)y0, x1, (uint16_t)y1, mag_color);
        lcd_line(x0, (uint16_t)p0, x1, (uint16_t)p1, phase_color);
    }

    if (bode_is_sweeping) {
        char progress[20];
        progress[0] = 'B';
        progress[1] = 'O';
        progress[2] = 'D';
        progress[3] = 'E';
        progress[4] = ' ';
        text_u32(&progress[5], (uint32_t)(bode_current_step + 1u));
        text_append(progress, "/", sizeof(progress));
        {
            char step_total[8];
            text_u32(step_total, (uint32_t)steps);
            text_append(progress, step_total, sizeof(progress));
        }
        lcd_text((uint16_t)(gx + 4u), (uint16_t)(gy + gh - 12u), progress, RGB565(255, 255, 0), text_bg, 1);
        scope_format_frequency_reading(label, bode_step_freq_hz);
        lcd_text((uint16_t)(gx + gw - 72u), (uint16_t)(gy + gh - 12u), label, RGB565(255, 255, 0), text_bg, 1);
    } else if (completed > 0u) {
        menu_text((uint16_t)(gx + 4u), (uint16_t)(gy + gh - 15u), tr(STR_BODE_DONE), RGB565(180, 220, 180), text_bg);
    }
}

void ui_draw_math_waveform(uint16_t gx, uint16_t gy, uint16_t gw, uint16_t gh) {
    if (!scope_math_mode || !scope_frame_valid ||
        !scope_ch_enabled[0] || !scope_ch_enabled[1] || gw < 4u || gh < 4u) {
        return;
    }

    int16_t center_y = (int16_t)(gy + gh / 2u);
    int16_t prev_y = -1;
    int16_t prev_x = 0;
    uint16_t math_color = RGB565(255, 0, 255);
    uint16_t width = (uint16_t)(gw - 3u);
    uint8_t slow_roll = scope_slow_roll_active();
    uint16_t sample_count = slow_roll ? scope_slow_roll_count :
        (uint16_t)(width / SCOPE_TRACE_STEP + 1u);
    if (!slow_roll && sample_count > SCOPE_TRACE_MAX_POINTS) sample_count = SCOPE_TRACE_MAX_POINTS;
    if (slow_roll && sample_count > SCOPE_SLOW_ROLL_MAX_POINTS) sample_count = SCOPE_SLOW_ROLL_MAX_POINTS;
    // Math uses the first operand's V/div and probe scale, independent of trace positions.
    uint8_t reference_ch = scope_math_op == 2u ? 1u : 0u;
    int32_t vdiv = (int32_t)scope_vdiv_mv_for_channel(reference_ch);

    for (uint16_t i = 0; i < sample_count; ++i) {
        uint16_t x_offset;
        uint8_t raw0;
        uint8_t raw1;
        if (slow_roll) {
            int16_t display_i = (int16_t)i + scope_roll_display_offset;
            if (display_i < 0 || display_i >= SCOPE_SLOW_ROLL_MAX_POINTS) {
                prev_y = -1;
                continue;
            }
            x_offset = (uint16_t)((uint32_t)display_i * width / (SCOPE_SLOW_ROLL_MAX_POINTS - 1u));
            raw0 = scope_slow_roll_raw_at(0, i);
            raw1 = scope_slow_roll_raw_at(1, i);
        } else {
            x_offset = (uint16_t)(i * SCOPE_TRACE_STEP);
            raw0 = scope_display_sample_raw(x_offset, 0, width);
            raw1 = scope_display_sample_raw(x_offset, 1, width);
        }
        int32_t mv0 = scope_raw_delta_mv(0, raw0);
        int32_t mv1 = scope_raw_delta_mv(1, raw1);
        int32_t mv = scope_math_op == 0u ? mv0 + mv1 :
            (scope_math_op == 1u ? mv0 - mv1 : mv1 - mv0);
        int32_t computed_y = center_y - (mv * 64) / (vdiv * 3);
        if (computed_y < gy + 1) computed_y = gy + 1;
        if (computed_y > gy + gh - 2) computed_y = gy + gh - 2;
        int16_t x = (int16_t)(gx + 1u + x_offset);
        if (prev_y != -1) {
            lcd_line(prev_x, prev_y, x, (int16_t)computed_y, math_color);
        }
        prev_x = x;
        prev_y = (int16_t)computed_y;
    }
}

uint8_t ui_handle_keys_math_menu(uint32_t events) {
    if (!ui_math_menu_visible) {
        return 0;
    }

    if (events & KEY_SAVE_LONG) {
        capture_screenshot_now();
        return 1;
    }

    uint8_t current_item;
    if (scope_fft_src == SCOPE_FFT_BODE) {
        current_item = bode_menu_order[scope_math_selected];
    } else {
        current_item = math_menu_order[scope_math_selected];
    }


    if (events & KEY_OK) {
        if (current_item == MENU_ITEM_BODE_START || 
            current_item == MENU_ITEM_BODE_STOP || 
            current_item == MENU_ITEM_BODE_STEPS) {
            ui_edit_digit_active = !ui_edit_digit_active;
            ui_edit_digit_index = 0;
        } else if (current_item == MENU_ITEM_BODE_SWEEP) {
            ui_edit_digit_active = 0;
            bode_begin_sweep();
        } else {
            ui_edit_digit_active = 0;
        }

        ui_render_local_change();
        return 1;
    }

    if (ui_edit_digit_active) {
        if (current_item != MENU_ITEM_BODE_START && 
            current_item != MENU_ITEM_BODE_STOP && 
            current_item != MENU_ITEM_BODE_STEPS) {
            ui_edit_digit_active = 0;
            ui_render_local_change();
            return 1;
        }

        uint8_t max_edit_index = current_item == MENU_ITEM_BODE_STEPS ? 3u : 4u;
        uint8_t idx = ui_edit_digit_index;

        if (events & (KEY_LEFT | KEY_RIGHT)) {
            ui_edit_digit_index = digit_index_step(idx, max_edit_index, (events & KEY_RIGHT) ? 1 : -1);
        } else if (events & (KEY_UP | KEY_DOWN)) {
            int8_t delta = (events & KEY_DOWN) ? 1 : -1;
            if (current_item == MENU_ITEM_BODE_START) {
                freq_field_edit(&bode_start_hz, &bode_start_unit, idx, delta);
            } else if (current_item == MENU_ITEM_BODE_STOP) {
                freq_field_edit(&bode_stop_hz, &bode_stop_unit, idx, delta);
            } else if (idx < 4u) {
                bode_steps = bode_clamp_steps(digit_edit(bode_steps, idx, delta));
            }
        }
        ui_render_local_change();
        return 1;
    }

    if (events & KEY_UP) {
        math_menu_step_selected(1); 
        ui_render_local_change();
        return 1;
    }
    else if (events & KEY_DOWN) {
        math_menu_step_selected(-1);
        ui_render_local_change();
        return 1;
    }
    else if (events & (KEY_LEFT | KEY_RIGHT)) {
        int8_t step = (events & KEY_RIGHT) ? 1 : -1;

        switch (current_item) {
            case MENU_ITEM_PLOT:
                if (step > 0) {
                    if (scope_fft_src < SCOPE_FFT_BODE) ++scope_fft_src; else scope_fft_src = SCOPE_FFT_OFF;
                } else {
                    if (scope_fft_src > SCOPE_FFT_OFF) --scope_fft_src; else scope_fft_src = SCOPE_FFT_BODE;
                }
                ui.scope_display = (scope_fft_src == SCOPE_FFT_XY) ? SCOPE_DISPLAY_XY : SCOPE_DISPLAY_YT;
                break;

            case MENU_ITEM_MATH_MODE:
                scope_math_mode = !scope_math_mode;
                break;

            case MENU_ITEM_MATH_OP:
                if (scope_math_mode) {
                    scope_math_op = (uint8_t)((scope_math_op + step + 3) % 3);
                }
                break;

            case MENU_ITEM_FFT_WINDOW:
                if (scope_fft_is_spectrum()) {
                    scope_fft_window = (uint8_t)((scope_fft_window + step + 4) % 4);
                }
                break;

            case MENU_ITEM_FFT_DISPLAY:
                if (scope_fft_is_spectrum()) {
                    scope_fft_display = (uint8_t)((scope_fft_display + step + 3) % 3);
                    for (uint16_t i = 0; i < FFT_SIZE / 2u; ++i) {
                        fft_history[i] = 0.0f;
                    }
                }
                break;

            case MENU_ITEM_HIDE_TRACES:
                scope_hide_traces = (uint8_t)((scope_hide_traces + step + 4) % 4);
                break;

            case MENU_ITEM_BODE_STEPS:
                break;
        }
        ui_render_local_change();
        return 1;
    }
    else if (events & KEY_MENU) {
        math_menu_close();
        ui_render_local_change();
    }

    return 1;
}

// Leaves the MATH / FFT / Bode menu, applying the chosen source and saving the
// menu state (written by the regular deferred settings flush).
void math_menu_close(void) {
    ui_math_menu_visible = 0;
    ui_edit_digit_active = 0;

    ui_settings.scope_math_mode = scope_math_mode;
    ui_settings.scope_math_op = scope_math_op;
    ui_settings.scope_fft_window = scope_fft_window;
    ui_settings.scope_fft_display = scope_fft_display;
    ui_settings.scope_math_selected = scope_math_selected;
    ui_settings.bode_start_hz = bode_start_hz;
    ui_settings.bode_stop_hz = bode_stop_hz;
    ui_settings.bode_steps = bode_steps;
    if (!(scope_fft_src == SCOPE_FFT_BODE && bode_is_sweeping)) {
        scope_fft_src_apply_from(scope_fft_src_menu_saved, scope_fft_src);
    }
    scope_fft_src_menu_saved = scope_fft_src;
    ui_settings.scope_fft_src = scope_fft_src;
    ui_settings.scope_hide_traces = scope_hide_traces;
    settings_note(&ui_settings);
}
