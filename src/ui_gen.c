// Signal generator: waveform, frequency editor, sweep / FM, arbitrary files.
#include "ui_internal.h"
uint8_t gen_freq_edit_pos;
uint8_t gen_freq_unit = GEN_DEFAULT_FREQ_UNIT;
uint8_t gen_deferred_apply;
uint16_t gen_deferred_apply_ms;
uint8_t gen_output_applied;
uint8_t gen_running;
uint8_t gen_sweep_menu_active = 0;
uint8_t gen_sweep_row_selected = SWEEP_ROW_MODE;   // sweep_row_t

// Rows editable with the digit editor.
static uint8_t sweep_row_has_digits(uint8_t row) {
    return (uint8_t)(row == SWEEP_ROW_TIME || row == SWEEP_ROW_START || row == SWEEP_ROW_STOP ||
                     row == SWEEP_ROW_FM_FREQ);
}

// Sweep parameters are inactive while the sweep is off, FM ones while FM is off.
static uint8_t sweep_row_disabled(uint8_t row) {
    if (row == SWEEP_ROW_TIME || row == SWEEP_ROW_START || row == SWEEP_ROW_STOP) {
        return (uint8_t)(gen_sweep_mode == 0u);
    }
    if (row == SWEEP_ROW_FM_SOURCE || row == SWEEP_ROW_FM_FREQ) {
        return (uint8_t)(gen_fm_mode == 0u);
    }
    return 0;
}
uint8_t gen_sweep_mode = 0;
uint32_t siggen_sweep_start_hz = 1;
uint32_t siggen_sweep_stop_hz = 9999;
uint16_t gen_sweep_ms = 1000;
uint8_t gen_fm_mode = 0;
uint8_t gen_fm_source = 0;
uint32_t gen_fm_freq_hz = 5;
uint32_t gen_sweep_elapsed_ms = 0;
uint8_t sweep_start_unit = 0;
uint8_t sweep_stop_unit = 0;
uint8_t fm_freq_unit = 0;
uint16_t gen_fm_phase;
uint8_t arb_file_index;
static uint8_t arb_loaded;
static uint16_t arb_sample_count;
static uint8_t arb_samples[2048];
static uint8_t arb_from_usb;          // the samples came over USB (ARB:LOAD), not from a file
static uint16_t arb_upload_expected;  // samples announced by ARB:LOAD, 0 = no upload running
static uint16_t arb_upload_count;
static const uint8_t gen_wave_order[] = {
    SIGGEN_WAVE_SINE,
    SIGGEN_WAVE_SQUARE,
    SIGGEN_WAVE_TRIANGLE,
    SIGGEN_WAVE_FULL,
    SIGGEN_WAVE_HALF,
    SIGGEN_WAVE_NOISE,
    SIGGEN_WAVE_DC,
    SIGGEN_WAVE_ARBITRARY,
    SIGGEN_WAVE_SAW,
    SIGGEN_WAVE_POS_STEP,
    SIGGEN_WAVE_REV_STEP,
    SIGGEN_WAVE_EXP_RISE,
    SIGGEN_WAVE_EXP_FALL,
    SIGGEN_WAVE_MULTI_AUDIO,
    SIGGEN_WAVE_SINKER_PULSE,
    SIGGEN_WAVE_LORENTZ,
};

static uint32_t gen_freq_unit_multiplier(uint8_t unit) {
    if (unit == 2u) {
        return 1000000u;
    }
    if (unit == 1u) {
        return 1000u;
    }
    return 1u;
}

uint32_t freq_clamp_display(uint32_t hz, uint8_t unit) {
    uint32_t mult = gen_freq_unit_multiplier(unit);
    if (!mult) return 1u;
    uint32_t value = hz / mult;
    uint32_t max_val = GEN_MAX_FREQ_HZ / mult;
    if (max_val > 9999u) max_val = 9999u;
    if (value < 1u) return 1u;
    if (value > max_val) return max_val;
    return value;
}

// Smallest unit (Hz, kHz, MHz) in which `hz` fits the four-digit field.
uint8_t freq_unit_fit(uint32_t hz) {
    uint8_t unit = 0;
    while (unit < 2u && hz > 9999u * gen_freq_unit_multiplier(unit)) {
        ++unit;
    }
    return unit;
}

// ---- four-digit field editor shared by the sweep and Bode menus ----
// Digit positions 0..3 (thousands..ones); position 4 selects the unit.

uint8_t digit_index_step(uint8_t index, uint8_t max_index, int8_t step) {
    if (step > 0) {
        return index < max_index ? (uint8_t)(index + 1u) : 0u;
    }
    return index > 0u ? (uint8_t)(index - 1u) : max_index;
}

uint32_t digit_edit(uint32_t value, uint8_t index, int8_t delta) {
    static const uint16_t place[4] = {1000u, 100u, 10u, 1u};
    uint32_t p = place[index & 3u];
    uint32_t d = (value / p) % 10u;
    uint32_t nd = (d + 10u + (uint32_t)(int32_t)delta) % 10u;
    return value - d * p + nd * p;
}

static uint32_t digit_edit_clamped(uint32_t value, uint8_t index, int8_t delta, uint32_t lo, uint32_t hi) {
    value = digit_edit(value, index, delta);
    return value < lo ? lo : (value > hi ? hi : value);
}

// Edits a frequency shown as four digits in `*unit`. Lowering the unit never
// goes below the one the value needs, so switching units cannot change it.
void freq_field_edit(uint32_t *hz, uint8_t *unit, uint8_t index, int8_t delta) {
    if (index < 4u) {
        uint32_t mult = gen_freq_unit_multiplier(*unit);
        uint32_t shown = digit_edit(freq_clamp_display(*hz, *unit), index, delta);
        uint32_t next = (shown ? shown : 1u) * mult;
        *hz = next > GEN_MAX_FREQ_HZ ? GEN_MAX_FREQ_HZ : next;
    } else {
        int8_t next = (int8_t)((int8_t)*unit + delta);
        uint8_t need = freq_unit_fit(*hz);
        if (next < 0) {
            next = 0;
        }
        if (next > 2) {
            next = 2;
        }
        *unit = (uint8_t)next < need ? need : (uint8_t)next;
    }
}

static uint16_t gen_freq_unit_max_value(uint8_t unit) {
    uint32_t max_value = GEN_MAX_FREQ_HZ / gen_freq_unit_multiplier(unit);

    if (max_value < 1u) {
        return 1u;
    }
    if (max_value > 9999u) {
        return 9999u;
    }
    return (uint16_t)max_value;
}

uint16_t gen_freq_editor_value(void) {
    uint32_t multiplier = gen_freq_unit_multiplier(gen_freq_unit);
    uint32_t value = ui.gen_freq_hz / multiplier;
    uint16_t max_value = gen_freq_unit_max_value(gen_freq_unit);

    if (value < 1u) {
        value = 1u;
    } else if (value > max_value) {
        value = max_value;
    }
    return (uint16_t)value;
}

static void gen_freq_set_editor_value(uint16_t value) {
    uint16_t max_value = gen_freq_unit_max_value(gen_freq_unit);
    uint32_t hz;

    if (value < 1u) {
        value = 1u;
    } else if (value > max_value) {
        value = max_value;
    }
    hz = (uint32_t)value * gen_freq_unit_multiplier(gen_freq_unit);
    if (hz < GEN_MIN_FREQ_HZ) {
        hz = GEN_MIN_FREQ_HZ;
    } else if (hz > GEN_MAX_FREQ_HZ) {
        hz = GEN_MAX_FREQ_HZ;
    }
    ui.gen_freq_hz = hz;
}

static void gen_freq_step_editor_unit(int8_t dir) {
    uint16_t value = gen_freq_editor_value();

    if (dir > 0) {
        if (gen_freq_unit + 1u < GEN_FREQ_UNIT_COUNT) {
            ++gen_freq_unit;
        }
    } else if (gen_freq_unit > 0u) {
        --gen_freq_unit;
    }
    gen_freq_set_editor_value(value);
}

void gen_freq_sync_editor_unit(void) {
    if (gen_freq_unit >= GEN_FREQ_UNIT_COUNT) {
        gen_freq_unit = 0;
    }
    while (gen_freq_unit + 1u < GEN_FREQ_UNIT_COUNT &&
           ui.gen_freq_hz > (uint32_t)gen_freq_unit_max_value(gen_freq_unit) *
                            gen_freq_unit_multiplier(gen_freq_unit)) {
        ++gen_freq_unit;
    }
}

uint32_t log_interpolate_u32(uint32_t start, uint32_t stop, float progress) {
    if (start < 1u) start = 1u;
    if (stop < 1u) stop = 1u;
    if (progress <= 0.0f) return start;
    if (progress >= 1.0f) return stop;

    float ratio = (float)stop / (float)start;
    float value = (float)start * fast_exp(fast_ln(ratio) * progress);
    uint32_t rounded = (uint32_t)(value + 0.5f);
    if (stop >= start) {
        if (rounded < start) rounded = start;
        if (rounded > stop) rounded = stop;
    } else {
        if (rounded > start) rounded = start;
        if (rounded < stop) rounded = stop;
    }
    return rounded;
}

static uint8_t gen_clamped_duty(void) {
    uint8_t duty = ui.gen_duty_percent;

    if (duty < 1u) {
        duty = 1u;
    } else if (duty > 100u) {
        duty = 100u;
    }
    return duty;
}

static uint8_t gen_clamped_amp_tenths(void) {
    uint8_t amp_tenths = ui.gen_amp_tenths_v;

    if (amp_tenths < 1u) {
        amp_tenths = 1u;
    } else if (amp_tenths > 33u) {
        amp_tenths = 33u;
    }
    return amp_tenths;
}

void gen_cycle_wave(int8_t dir) {
    uint8_t idx = 0;
    uint8_t count = (uint8_t)sizeof(gen_wave_order);

    for (uint8_t i = 0; i < count; ++i) {
        if (gen_wave_order[i] == ui.gen_wave) {
            idx = i;
            break;
        }
    }

    if (dir > 0) {
        idx = (uint8_t)((idx + 1u) % count);
    } else {
        idx = idx == 0u ? (uint8_t)(count - 1u) : (uint8_t)(idx - 1u);
    }
    ui.gen_wave = gen_wave_order[idx];
    gen_normalize_param();
    if (ui.gen_wave == SIGGEN_WAVE_ARBITRARY) {
        ui.gen_param = GEN_PARAM_FREQ;
        arb_scan_files();
        if (arb_file_index >= arb_file_count() && arb_file_count() > 0) {
            arb_file_index = 0;
        }
        arb_load_waveform();
    }
}

static uint8_t gen_wave_uses_duty(void) {
    if (ui.gen_wave == SIGGEN_WAVE_ARBITRARY) {
        return 1;
    }
    return ui.gen_wave == SIGGEN_WAVE_SQUARE ||
           ui.gen_wave == SIGGEN_WAVE_TRIANGLE ||
           ui.gen_wave == SIGGEN_WAVE_SINKER_PULSE;
}

static uint8_t gen_param_available(uint8_t param) {
    if (ui.gen_wave == SIGGEN_WAVE_ARBITRARY) {
        return 1;
    }
    return param != GEN_PARAM_DUTY || gen_wave_uses_duty();
}

void gen_normalize_param(void) {
    if (ui.gen_param >= GEN_PARAM_COUNT || !gen_param_available(ui.gen_param)) {
        ui.gen_param = GEN_PARAM_FREQ;
    }
}

static uint8_t gen_preview_cycles_for(uint32_t freq_hz) {
    if (freq_hz < 100u) {
        return 1;
    }
    if (freq_hz < 1000u) {
        return 2;
    }
    if (freq_hz < 10000u) {
        return 3;
    }
    if (freq_hz < 100000u) {
        return 5;
    }
    if (freq_hz < 1000000u) {
        return 7;
    }
    return 9;
}

static uint8_t gen_preview_cycles(void) {
    return gen_preview_cycles_for(ui.gen_freq_hz);
}

static uint16_t gen_preview_exp_rise(uint8_t phase) {
    uint32_t x = phase;
    return (uint16_t)((x * x * x) / (255u * 255u));
}

static uint16_t gen_preview_lorentz(uint8_t phase) {
    int32_t x = (int32_t)phase - 128;
    uint32_t g2 = 23u * 23u;
    uint32_t x2 = (uint32_t)(x * x);
    return (uint16_t)(255u * g2 / (x2 + g2));
}

static uint16_t gen_preview_sample(uint8_t phase, uint16_t point) {
    uint8_t duty = gen_clamped_duty();
    uint16_t split = (uint16_t)((uint32_t)duty * 255u / 100u);
    uint16_t value;

    if (ui.gen_wave == SIGGEN_WAVE_SQUARE && duty >= 100u) {
        return 255u;
    }
    if (split < 1u) {
        split = 1u;
    } else if (split > 254u) {
        split = 254u;
    }

    if (ui.gen_wave == SIGGEN_WAVE_SQUARE) {
        return phase < split ? 255u : 0u;
    } else if (ui.gen_wave == SIGGEN_WAVE_SAW) {
        return phase;
    } else if (ui.gen_wave == SIGGEN_WAVE_TRIANGLE) {
        if (phase < split) {
            return (uint16_t)((uint32_t)phase * 255u / split);
        }
        return (uint16_t)((uint32_t)(255u - phase) * 255u / (255u - split));
    } else if (ui.gen_wave == SIGGEN_WAVE_HALF) {
        int16_t signed_sample = phase < 128u ? scope_sine_interp(phase) : 0;
        if (signed_sample <= 0) {
            return 0;
        }
        return (uint16_t)((uint16_t)signed_sample * 255u / 64u);
    } else if (ui.gen_wave == SIGGEN_WAVE_FULL) {
        int16_t signed_sample = scope_sine_interp(phase);
        if (signed_sample < 0) {
            signed_sample = (int16_t)-signed_sample;
        }
        return (uint16_t)((uint16_t)signed_sample * 255u / 64u);
    } else if (ui.gen_wave == SIGGEN_WAVE_POS_STEP) {
        value = (uint16_t)((phase / 51u) * 64u);
        if (value > 255u) {
            value = 255u;
        }
        return value;
    } else if (ui.gen_wave == SIGGEN_WAVE_REV_STEP) {
        value = (uint16_t)(255u - (phase / 51u) * 64u);
        if (value > 255u) {
            value = 0;
        }
        return value;
    } else if (ui.gen_wave == SIGGEN_WAVE_EXP_RISE) {
        return gen_preview_exp_rise(phase);
    } else if (ui.gen_wave == SIGGEN_WAVE_EXP_FALL) {
        return (uint16_t)(255u - gen_preview_exp_rise(phase));
    } else if (ui.gen_wave == SIGGEN_WAVE_NOISE) {
        uint32_t n = (uint32_t)point * 1103515245u + (uint32_t)phase * 12345u + 0x9E37u;
        return (uint16_t)((n >> 24) & 0xFFu);
    } else if (ui.gen_wave == SIGGEN_WAVE_DC) {
        return 255u;
    } else if (ui.gen_wave == SIGGEN_WAVE_MULTI_AUDIO) {
        int16_t value = (int16_t)(scope_sine_interp(phase) +
                                  scope_sine_interp((uint16_t)(phase * 3u)) / 2 +
                                  scope_sine_interp((uint16_t)(phase * 5u)) / 3);
        if (value < -64) {
            value = -64;
        } else if (value > 64) {
            value = 64;
        }
        return (uint16_t)((uint16_t)(value + 64) * 255u / 128u);
    } else if (ui.gen_wave == SIGGEN_WAVE_SINKER_PULSE) {
        if (phase < split) {
            return (uint16_t)(255u - (uint32_t)phase * 255u / split);
        }
        return 0;
    } else if (ui.gen_wave == SIGGEN_WAVE_ARBITRARY) {
        uint16_t count = arb_sample_count;
        uint16_t idx;

        if (count == 0) {
            return 0;
        }
        idx = (uint16_t)((uint32_t)phase * count / 255u);
        if (idx >= count) {
            idx = (uint16_t)(count - 1u);
        }
        return arb_samples[idx];
    } else if (ui.gen_wave == SIGGEN_WAVE_LORENTZ) {
        return gen_preview_lorentz(phase);
    } else {
        int16_t signed_sample = scope_sine_interp(phase);
        return (uint16_t)((uint16_t)(signed_sample + 64) * 255u / 128u);
    }
}

static int16_t gen_wave_preview_y(uint16_t point, uint16_t width, int16_t center, int16_t amp) {
    uint16_t repeated_point;
    uint8_t phase;
    uint16_t sample;
    int16_t scaled_amp;

    if (!width) {
        return center;
    }

    repeated_point = (uint16_t)((uint32_t)point * 256u * gen_preview_cycles() / width);
    phase = (uint8_t)repeated_point;
    sample = gen_preview_sample(phase, repeated_point);
    scaled_amp = (int16_t)((int32_t)amp * gen_clamped_amp_tenths() / 33);
    if (scaled_amp < 1) {
        scaled_amp = 1;
    }
    return (int16_t)(center + scaled_amp - (int16_t)((uint32_t)sample * (uint16_t)(scaled_amp * 2) / 255u));
}

void gen_build_view(scr_gen_view_t *v) {
    static char arb_pts[8];
    uint8_t wave = ui.gen_wave < SIGGEN_WAVE_COUNT ? ui.gen_wave : (uint8_t)SIGGEN_WAVE_SINE;

    v->status = ui_build_status();
    v->chrome = ui.chrome_visible;
    v->show_softkeys = 1;
    v->wave = wave;
    v->running = ui.running;
    v->param = ui.gen_param < GEN_PARAM_COUNT ? ui.gen_param : (uint8_t)GEN_PARAM_FREQ;
    v->edit_pos = gen_freq_edit_pos;
    format_gen_freq_digits(v->freq_digits);
    v->freq_unit = gen_freq_unit < GEN_FREQ_UNIT_COUNT ? gen_freq_unit : 0u;
    v->duty_enabled = gen_param_available(GEN_PARAM_DUTY);
    format_u16_3(gen_clamped_duty(), v->duty_digits);
    format_u8_2(gen_clamped_amp_tenths(), v->amp_digits);
    v->arb_name = 0;
    v->arb_points = 0;
    if (wave == SIGGEN_WAVE_ARBITRARY) {
        v->arb_name = arb_from_usb ? "USB" : (arb_file_index < arb_file_count() ? arb_file_name(arb_file_index) : 0);
        text_u32(arb_pts, arb_sample_count);
        v->arb_points = arb_pts;
    }
    v->preview = gen_wave_preview_y;
    v->sweep_menu = gen_sweep_menu_active;
    v->sweep_row = gen_sweep_row_selected;
    v->sweep_edit = ui_edit_digit_active;
    v->sweep_edit_index = ui_edit_digit_index;
    v->sweep_mode = gen_sweep_mode;
    format_4_digits(gen_sweep_ms, v->sweep_ms);
    format_4_digits(freq_clamp_display(siggen_sweep_start_hz, sweep_start_unit), v->sweep_start);
    v->sweep_start_unit = sweep_start_unit;
    format_4_digits(freq_clamp_display(siggen_sweep_stop_hz, sweep_stop_unit), v->sweep_stop);
    v->sweep_stop_unit = sweep_stop_unit;
    v->fm_mode = gen_fm_mode;
    v->fm_source = gen_fm_source;
    format_4_digits(freq_clamp_display(gen_fm_freq_hz, fm_freq_unit), v->fm_freq);
    v->fm_unit = fm_freq_unit;
}

void gen_step_param(int8_t dir) {
    do {
        cycle_u8(&ui.gen_param, GEN_PARAM_COUNT, dir);
    } while (!gen_param_available(ui.gen_param));
    gen_freq_edit_pos = 0;
    if (ui.gen_param == GEN_PARAM_FREQ && ui.gen_wave != SIGGEN_WAVE_ARBITRARY) {
        gen_freq_sync_editor_unit();
    }
}

void gen_select_param(uint8_t param) {
    if (param < GEN_PARAM_COUNT && gen_param_available(param)) {
        ui.gen_param = param;
    }
    gen_freq_edit_pos = 0;
    if (ui.gen_param == GEN_PARAM_FREQ && ui.gen_wave != SIGGEN_WAVE_ARBITRARY) {
        gen_freq_sync_editor_unit();
    }
}

static uint8_t gen_param_edit_last_pos(uint8_t param) {
    if (ui.gen_wave == SIGGEN_WAVE_ARBITRARY) {
        return 0;
    }
    if (param == GEN_PARAM_FREQ) {
        return GEN_FREQ_EDIT_UNIT;
    }
    if (param == GEN_PARAM_DUTY) {
        return (uint8_t)(GEN_DUTY_EDIT_DIGITS - 1u);
    }
    if (param == GEN_PARAM_AMP) {
        return (uint8_t)(GEN_AMP_EDIT_DIGITS - 1u);
    }
    return 0;
}

static uint8_t gen_param_has_editor(uint8_t param) {
    if (ui.gen_wave == SIGGEN_WAVE_ARBITRARY) {
        return 0;
    }
    return param == GEN_PARAM_FREQ || param == GEN_PARAM_DUTY || param == GEN_PARAM_AMP;
}

void gen_advance_editor_or_param(int8_t dir) {
    uint8_t last = gen_param_edit_last_pos(ui.gen_param);

    if (!gen_param_has_editor(ui.gen_param)) {
        gen_step_param(dir);
    } else if (dir > 0) {
        if (gen_freq_edit_pos < last) {
            ++gen_freq_edit_pos;
        } else {
            gen_step_param(1);
        }
    } else {
        if (gen_freq_edit_pos > 0u) {
            --gen_freq_edit_pos;
        } else {
            gen_step_param(-1);
        }
    }
}

void gen_select_or_advance_param(uint8_t param) {
    if (ui.gen_param == param && gen_param_has_editor(param)) {
        gen_advance_editor_or_param(1);
    } else {
        if (param < GEN_PARAM_COUNT && gen_param_available(param)) {
            ui.gen_param = param;
        }
        gen_freq_edit_pos = 0;
        if (ui.gen_param == GEN_PARAM_FREQ && ui.gen_wave != SIGGEN_WAVE_ARBITRARY) {
            gen_freq_sync_editor_unit();
        }
    }
}

static void gen_adjust_frequency(int8_t dir) {
    if (gen_freq_edit_pos == GEN_FREQ_EDIT_UNIT) {
        gen_freq_step_editor_unit(dir);
    } else {
        static const uint16_t place_values[GEN_FREQ_EDIT_DIGITS] = {1000u, 100u, 10u, 1u};
        int32_t value = (int32_t)gen_freq_editor_value();
        uint16_t place = place_values[gen_freq_edit_pos];

        if (dir > 0) {
            value += place;
        } else {
            value -= place;
        }
        gen_freq_set_editor_value(value < 1 ? 1u : (uint16_t)value);
    }
}

static void gen_adjust_duty(int8_t dir) {
    static const uint8_t place_values[GEN_DUTY_EDIT_DIGITS] = {100u, 10u, 1u};
    int16_t value = ui.gen_duty_percent;
    uint8_t pos = gen_freq_edit_pos >= GEN_DUTY_EDIT_DIGITS ? (GEN_DUTY_EDIT_DIGITS - 1u) : gen_freq_edit_pos;

    if (dir > 0) {
        value = (int16_t)(value + place_values[pos]);
    } else {
        value = (int16_t)(value - place_values[pos]);
    }
    if (value < 1) {
        value = 1;
    } else if (value > 100) {
        value = 100;
    }
    ui.gen_duty_percent = (uint8_t)value;
}

static void gen_adjust_amp(int8_t dir) {
    static const uint8_t place_values[GEN_AMP_EDIT_DIGITS] = {10u, 1u};
    int16_t value = ui.gen_amp_tenths_v;
    uint8_t pos = gen_freq_edit_pos >= GEN_AMP_EDIT_DIGITS ? (GEN_AMP_EDIT_DIGITS - 1u) : gen_freq_edit_pos;

    if (dir > 0) {
        value = (int16_t)(value + place_values[pos]);
    } else {
        value = (int16_t)(value - place_values[pos]);
    }
    if (value < 1) {
        value = 1;
    } else if (value > 33) {
        value = 33;
    }
    ui.gen_amp_tenths_v = (uint8_t)value;
}

static void gen_schedule_deferred_apply(void) {
    gen_deferred_apply = 1;
    gen_deferred_apply_ms = GEN_DEFERRED_APPLY_MS;
}

void gen_prepare_state(void) {
    if (ui.gen_wave >= SIGGEN_WAVE_COUNT) {
        ui.gen_wave = SIGGEN_WAVE_SINE;
    }
    if (ui.gen_freq_hz < GEN_MIN_FREQ_HZ) {
        ui.gen_freq_hz = GEN_MIN_FREQ_HZ;
    } else if (ui.gen_freq_hz > GEN_MAX_FREQ_HZ) {
        ui.gen_freq_hz = GEN_MAX_FREQ_HZ;
    }
    if (ui.gen_param >= GEN_PARAM_COUNT) {
        ui.gen_param = GEN_PARAM_FREQ;
    }
    gen_normalize_param();
    if (ui.gen_duty_percent < 1u) {
        ui.gen_duty_percent = GEN_DEFAULT_DUTY_PERCENT;
    } else if (ui.gen_duty_percent > 100u) {
        ui.gen_duty_percent = 100;
    }
    if (ui.gen_amp_tenths_v < 1u) {
        ui.gen_amp_tenths_v = GEN_DEFAULT_AMP_TENTHS;
    } else if (ui.gen_amp_tenths_v > 33u) {
        ui.gen_amp_tenths_v = 33;
    }
}

uint32_t gen_get_current_sweep_freq(void) {
    if (gen_sweep_mode != 0 && gen_sweep_ms != 0) {
        uint32_t start = siggen_sweep_start_hz ? siggen_sweep_start_hz : 1u;   // never drive 0 Hz
        uint32_t stop = siggen_sweep_stop_hz ? siggen_sweep_stop_hz : 1u;
        uint32_t duration = gen_sweep_ms;
        float progress;

        if (gen_sweep_elapsed_ms >= duration) {
            return stop;
        }
        progress = (float)gen_sweep_elapsed_ms / (float)duration;

        if (gen_sweep_mode == 1) {
            float value = (float)start + ((float)stop - (float)start) * progress;
            return (uint32_t)(value + 0.5f);
        }
        if (gen_sweep_mode == 2) {
            return log_interpolate_u32(start, stop, progress);
        }
    }

    if (gen_fm_mode != 0 && gen_fm_freq_hz != 0) {
        uint32_t carrier = ui.gen_freq_hz;
        uint32_t deviation = carrier >> 2;
        if (deviation > 1000u) deviation = 1000u;
        if (deviation == 0)    deviation = 1u;
        int32_t offset = 0;

        if (gen_fm_source == 0) {
            uint8_t index = (uint8_t)(gen_fm_phase >> 10);
            uint8_t next = (uint8_t)((index + 1u) & 63u);
            uint16_t frac = (uint16_t)(gen_fm_phase & 1023u);
            int32_t sine = (int32_t)scope_sine_lut[index] * (1024 - frac) +
                           (int32_t)scope_sine_lut[next] * frac;
            sine = (sine + (sine >= 0 ? 512 : -512)) / 1024;
            offset = sine * (int32_t)deviation / 64;
        } else if (gen_fm_source == 1) {
            int32_t triangle = gen_fm_phase < 32768u ?
                (int32_t)gen_fm_phase * 2 - 32768 :
                98303 - (int32_t)gen_fm_phase * 2;
            offset = triangle * (int32_t)deviation / 32768;
        } else if (gen_fm_source == 2) {
            offset = gen_fm_phase < 32768u ?
                (int32_t)deviation : -(int32_t)deviation;
        }

        int32_t final_freq = (int32_t)carrier + offset;
        if (final_freq < 1)    return 1u;
        if (final_freq > (int32_t)GEN_MAX_FREQ_HZ) return GEN_MAX_FREQ_HZ;
        return (uint32_t)final_freq;
    }

    return ui.gen_freq_hz;
}

void gen_apply(void) {
    gen_prepare_state();
    if (!gen_running && !gen_output_applied) {
        gen_deferred_apply = 0;
        gen_deferred_apply_ms = 0;
        return;
    }
    uint32_t target_freq = (gen_running && (gen_sweep_mode != 0 || gen_fm_mode != 0)) ? 
                           gen_get_current_sweep_freq() : ui.gen_freq_hz;
    siggen_configure(gen_running,
                     ui.gen_wave,
                     target_freq,
                     ui.gen_duty_percent,
                     ui.gen_amp_tenths_v);
    gen_output_applied = gen_running ? 1u : 0u;
    gen_deferred_apply = 0;
    gen_deferred_apply_ms = 0;
}

void gen_stop(void) {
    gen_running = 0;
    gen_output_applied = 0;
    gen_deferred_apply = 0;
    gen_deferred_apply_ms = 0;
    gen_sweep_elapsed_ms = 0;
    gen_fm_phase = 0;
    siggen_shutdown();
}

void arb_load_waveform(void) {
    arb_from_usb = 0;
    if (arb_file_index < arb_file_count()) {
        if (arb_load_file(arb_file_index, arb_samples, 2048)) {
            arb_sample_count = arb_file_sample_count(arb_file_index);
            if (arb_sample_count == 0) {
                arb_sample_count = 1;
            }
            siggen_set_arb_waveform(arb_samples, arb_sample_count);
            arb_loaded = 1;
            return;
        }
    }
    arb_sample_count = 0;
    arb_loaded = 0;
    siggen_set_arb_waveform(0, 0);
}

uint8_t gen_adjust_current_value(int8_t dir, uint8_t repeat) {
    if (ui.gen_wave == SIGGEN_WAVE_ARBITRARY) {
        if (ui.gen_param == GEN_PARAM_WAVE) {
            gen_cycle_wave((int8_t)-dir);
            gen_apply();
            return 2;
        }
        if (repeat) {
            return 0;
        }
        if (ui.gen_param == GEN_PARAM_FREQ) {
            uint8_t count = arb_file_count();
            if (count > 0) {
                if (dir > 0) {
                    arb_file_index = (uint8_t)((arb_file_index + 1u) % count);
                } else {
                    arb_file_index = arb_file_index == 0 ? (uint8_t)(count - 1u) : (uint8_t)(arb_file_index - 1u);
                }
                arb_load_waveform();
                gen_apply();
            }
            return 2;
        }
        if (ui.gen_param == GEN_PARAM_DUTY) {
            return 0;
        }
    }
    if (ui.gen_param == GEN_PARAM_WAVE) {
        if (repeat) {
            return 0;
        }
        gen_cycle_wave((int8_t)-dir);
        gen_apply();
        return 2;
    }
    // Digit editors auto-repeat with the input layer's acceleration ramp; the
    // hardware update is deferred while a key is held so the DDS is written
    // once the value settles.
    if (ui.gen_param == GEN_PARAM_DUTY) {
        gen_adjust_duty(dir);
        gen_schedule_deferred_apply();
        return 2;
    }
    if (ui.gen_param == GEN_PARAM_AMP) {
        gen_adjust_amp(dir);
        gen_schedule_deferred_apply();
        return 2;
    }
    if (repeat && gen_freq_edit_pos == GEN_FREQ_EDIT_UNIT) {
        return 0;   // never race through Hz/kHz/MHz
    }

    uint8_t old_cycles = gen_preview_cycles();
    gen_adjust_frequency(dir);
    if (repeat) {
        gen_schedule_deferred_apply();
    } else {
        gen_apply();
    }
    return old_cycles == gen_preview_cycles() ? 1u : 2u;
}

uint8_t ui_handle_keys_gen_sweep_menu(uint32_t events) {
    if (!gen_sweep_menu_active) {
        return 0;
    }

    if (events & KEY_SAVE_LONG) {
        capture_screenshot_now();
        return 1; 
    }

    if (events & KEY_OK) {
        if (sweep_row_disabled(gen_sweep_row_selected)) {
            return 1;
        }

        if (sweep_row_has_digits(gen_sweep_row_selected)) {
            ui_edit_digit_active = !ui_edit_digit_active;
            ui_edit_digit_index = 0;
        } else {
            ui_edit_digit_active = 0;
        }

        ui_render_local_change();
        return 1;
    }

    if (ui_edit_digit_active) {
        if (sweep_row_disabled(gen_sweep_row_selected)) {
            ui_edit_digit_active = 0;
            ui_render_local_change();
            return 1;
        }

        uint8_t max_edit_index = gen_sweep_row_selected == SWEEP_ROW_FM_FREQ ? 3u : 4u;   // FM freq has no unit
        uint8_t idx = ui_edit_digit_index;

        if (events & (KEY_LEFT | KEY_RIGHT)) {
            ui_edit_digit_index = digit_index_step(idx, max_edit_index, (events & KEY_RIGHT) ? 1 : -1);
        } else if (events & (KEY_UP | KEY_DOWN)) {
            int8_t delta = (events & KEY_DOWN) ? 1 : -1;
            if (gen_sweep_row_selected == SWEEP_ROW_START) {
                freq_field_edit(&siggen_sweep_start_hz, &sweep_start_unit, idx, delta);
            } else if (gen_sweep_row_selected == SWEEP_ROW_STOP) {
                freq_field_edit(&siggen_sweep_stop_hz, &sweep_stop_unit, idx, delta);
            } else if (idx < 4u && gen_sweep_row_selected == SWEEP_ROW_TIME) {
                gen_sweep_ms = (uint16_t)digit_edit_clamped(gen_sweep_ms, idx, delta, 100u, 9999u);
            } else if (idx < 4u && gen_sweep_row_selected == SWEEP_ROW_FM_FREQ) {
                gen_fm_freq_hz = digit_edit_clamped(gen_fm_freq_hz, idx, delta, 1u, SETTINGS_SIGGEN_FM_MAX_HZ);
            }
        }
        ui_render_local_change();
        return 1;
    }

    if (events & KEY_DOWN) {
        if (gen_sweep_row_selected > 0) {
            gen_sweep_row_selected--;
        } else {
            gen_sweep_row_selected = SWEEP_ROW_COUNT - 1u;
        }
        ui_render_local_change();
        return 1;
    } 
    else if (events & KEY_UP) {
        if (gen_sweep_row_selected + 1u < SWEEP_ROW_COUNT) {
            gen_sweep_row_selected++;
        } else {
            gen_sweep_row_selected = SWEEP_ROW_MODE;
        }
        ui_render_local_change();
        return 1;
    } 
    else if (events & (KEY_LEFT | KEY_RIGHT)) {
        int8_t step = (events & KEY_RIGHT) ? 1 : -1;
        
        switch (gen_sweep_row_selected) {
            case SWEEP_ROW_MODE:
                gen_sweep_mode = (uint8_t)((gen_sweep_mode + step + 3) % 3);
                if (gen_sweep_mode) {
                    gen_fm_mode = 0;
                    gen_fm_phase = 0;
                }
                break;
            case SWEEP_ROW_FM:
                gen_fm_mode = (uint8_t)((gen_fm_mode + step + 2) % 2);
                if (gen_fm_mode) {
                    gen_sweep_mode = 0;
                    gen_sweep_elapsed_ms = 0;
                }
                break;
            case SWEEP_ROW_FM_SOURCE:
                gen_fm_source = (uint8_t)((gen_fm_source + step + 3) % 3);
                break;
        }
        ui_render_local_change();
        return 1;
    }

    if (events & KEY_MENU) {
        gen_sweep_menu_active = 0;
        ui_edit_digit_active = 0;
        ui_render(); 
        return 1;
    }

    return 1;
}

void gen_sweep_menu_close(void) {
    gen_sweep_menu_active = 0;
    ui_edit_digit_active = 0;
    gen_sweep_row_selected = SWEEP_ROW_MODE;
}

// ---------------------------------------------------------------------------
// Keys on the generator screen (dispatched by ui_keys.c)
// ---------------------------------------------------------------------------

// F1 waveform, F2 frequency, F3 duty, F4 amplitude.
void gen_on_softkey(uint8_t index) {
    static const uint8_t params[4] = {GEN_PARAM_WAVE, GEN_PARAM_FREQ, GEN_PARAM_DUTY, GEN_PARAM_AMP};
    if (index == 0u) {
        gen_select_param(GEN_PARAM_WAVE);
    } else {
        gen_select_or_advance_param(params[index & 3u]);
    }
    ui_render_gen_params();
}

// OK switches the output.
void gen_on_ok(void) {
    ui.running ^= 1u;
    gen_running = ui.running ? 1u : 0u;
    gen_apply();
    ui_render_mode_content();
}

void gen_on_auto(void) {
    gen_select_or_advance_param(GEN_PARAM_DUTY);
    ui_render_gen_params();
}

void gen_on_save(void) {
    ui_render_local_change();
}

void gen_on_channel(uint8_t ch) {
    (void)ch;
}

void gen_on_adjust(int8_t dir, uint8_t repeat) {
    (void)gen_adjust_current_value(dir, repeat);
}


// ---------------------------------------------------------------------------
// Arbitrary waveform over USB: ARB:LOAD <n>, ARB:DATA <hex>..., ARB:END
// (remote.c). The samples go straight into the ARB buffer; the generator
// reloads the FPGA from it only at ARB:END.
// ---------------------------------------------------------------------------

ui_remote_status_t ui_remote_arb_begin(uint16_t count) {
    if (bode_siggen_active) {
        return UI_REMOTE_E_BUSY;
    }
    if (count < 2u || count > sizeof(arb_samples)) {
        return UI_REMOTE_E_RANGE;
    }
    arb_upload_expected = count;
    arb_upload_count = 0;
    return UI_REMOTE_OK;
}

ui_remote_status_t ui_remote_arb_data(const uint8_t *samples, uint16_t count) {
    if (!arb_upload_expected) {
        return UI_REMOTE_E_STATE;
    }
    if (count > (uint16_t)(arb_upload_expected - arb_upload_count)) {
        arb_upload_expected = 0;   // more than announced: the upload is dropped
        return UI_REMOTE_E_RANGE;
    }
    for (uint16_t i = 0; i < count; ++i) {
        arb_samples[arb_upload_count++] = samples[i];
    }
    return UI_REMOTE_OK;
}

ui_remote_status_t ui_remote_arb_end(void) {
    if (!arb_upload_expected) {
        return UI_REMOTE_E_STATE;
    }
    if (arb_upload_count != arb_upload_expected) {
        arb_upload_expected = 0;
        return UI_REMOTE_E_RANGE;
    }
    arb_upload_expected = 0;
    if (bode_siggen_active) {
        return UI_REMOTE_E_BUSY;
    }
    arb_sample_count = arb_upload_count;
    arb_loaded = 1;
    arb_from_usb = 1;
    siggen_set_arb_waveform(arb_samples, arb_sample_count);
    ui.gen_wave = SIGGEN_WAVE_ARBITRARY;
    gen_normalize_param();
    gen_prepare_state();
    gen_apply();
    if (ui.mode == UI_MODE_GEN && ui.overlay == UI_OVERLAY_NONE) {
        ui_render_mode_content();
    }
    return UI_REMOTE_OK;
}

// One sample per line, 0..255, as the CSV reader on the drive expects.
static uint8_t arb_csv_render(uint32_t offset, uint8_t *dst, uint16_t len) {
    static uint32_t row_offset;
    static uint16_t row;
    char text[5];
    uint8_t n;

    if (offset < row_offset) {
        row_offset = 0;
        row = 0;
    }
    while (len) {
        if (row >= arb_sample_count) {   // past the end: never asked for, but stay bounded
            *dst++ = '\n';
            --len;
            continue;
        }
        text_u32(text, arb_samples[row]);
        n = text_len(text);
        text[n++] = '\n';
        if (offset >= row_offset + n) {
            row_offset += n;
            ++row;
            continue;
        }
        *dst++ = (uint8_t)text[offset - row_offset];
        ++offset;
        --len;
    }
    return 1;
}

static uint32_t arb_csv_size(void) {
    uint32_t size = 0;
    char text[4];
    for (uint16_t i = 0; i < arb_sample_count; ++i) {
        text_u32(text, arb_samples[i]);
        size += (uint32_t)text_len(text) + 1u;
    }
    return size;
}

ui_remote_status_t ui_remote_arb_save(uint8_t *index) {
    if (!arb_loaded || !arb_sample_count) {
        return UI_REMOTE_E_STATE;
    }
    if (!usb_msc_store_file("ARB_", "CSV", arb_csv_size(), arb_csv_render)) {
        return UI_REMOTE_E_STORAGE;
    }
    *index = usb_msc_saved_index();
    return UI_REMOTE_OK;
}

void ui_remote_arb(ui_remote_arb_t *out) {
    out->count = arb_loaded ? arb_sample_count : 0u;
    out->from_usb = arb_from_usb;
    out->pending = arb_upload_expected ? (uint16_t)(arb_upload_expected - arb_upload_count) : 0u;
}
