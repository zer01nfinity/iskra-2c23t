#include "meter.h"

#include <stdint.h>

static uint8_t str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a++ != *b++) {
            return 0;
        }
    }
    return *a == *b;
}

typedef struct {
    const char *name;
    uint8_t kind;
    int8_t exp3;
} unit_entry_t;

static const unit_entry_t units[] = {
    {"V", METER_KIND_VOLT, 0},     {"MV", METER_KIND_VOLT, -1},
    {"A", METER_KIND_AMP, 0},      {"MA", METER_KIND_AMP, -1},   {"UA", METER_KIND_AMP, -2},
    {"OHM", METER_KIND_OHM, 0},    {"KOHM", METER_KIND_OHM, 1},  {"MOHM", METER_KIND_OHM, 2},
    {"F", METER_KIND_FARAD, 0},    {"MF", METER_KIND_FARAD, -1}, {"UF", METER_KIND_FARAD, -2},
    {"NF", METER_KIND_FARAD, -3},  {"DEG", METER_KIND_DEG, 0},
};

uint8_t meter_unit_parse(const char *unit, meter_unit_t *out) {
    if (!unit) {
        return 0;
    }
    for (uint8_t i = 0; i < (uint8_t)(sizeof(units) / sizeof(units[0])); ++i) {
        if (str_eq(unit, units[i].name)) {
            out->kind = units[i].kind;
            out->exp3 = units[i].exp3;
            return 1;
        }
    }
    return 0;
}

const char *meter_unit_name(meter_unit_t unit) {
    for (uint8_t i = 0; i < (uint8_t)(sizeof(units) / sizeof(units[0])); ++i) {
        if (units[i].kind == unit.kind && units[i].exp3 == unit.exp3) {
            return units[i].name;
        }
    }
    return "";
}

uint8_t meter_text_decimals(const char *text) {
    uint8_t n = 0;
    uint8_t after = 0;
    if (!text) {
        return 0;
    }
    while (*text) {
        if (*text == '.') {
            after = 1;
        } else if (after && *text >= '0' && *text <= '9') {
            ++n;
        }
        ++text;
    }
    return n;
}

static int32_t div_round(int32_t value, int32_t divisor) {
    // Work on the magnitude in 32-bit unsigned so INT32_MIN is fine too.
    uint32_t mag = value < 0 ? 0u - (uint32_t)value : (uint32_t)value;
    uint32_t q = (mag + (uint32_t)divisor / 2u) / (uint32_t)divisor;
    return value < 0 ? -(int32_t)q : (int32_t)q;
}

uint8_t meter_convert(int32_t fixed, int8_t from_exp3, int8_t to_exp3, int32_t *out) {
    int8_t shift = (int8_t)(from_exp3 - to_exp3);
    int32_t value = fixed;

    while (shift > 0) {
        if (value > 2147483 || value < -2147483) {
            return 0;
        }
        value *= 1000;
        --shift;
    }
    while (shift < 0) {
        value = div_round(value, 1000);
        ++shift;
    }
    *out = value;
    return 1;
}

void meter_format(int32_t fixed, uint8_t decimals, char out[12]) {
    static const int32_t pow10[5] = {1, 10, 100, 1000, 10000};
    char tmp[12];
    uint8_t n = 0;
    uint8_t pos = 0;
    int32_t counts;
    uint32_t mag;

    if (decimals > 4u) {
        decimals = 4u;
    }
    counts = div_round(fixed, pow10[4 - decimals]);
    mag = counts < 0 ? 0u - (uint32_t)counts : (uint32_t)counts;
    if (mag > 99999999u) {
        mag = 99999999u;   // saturate: sign + 8 digits + point + NUL fit in out[12]
    }
    do {
        tmp[n++] = (char)('0' + mag % 10u);
        mag /= 10u;
    } while (mag);
    while (n <= decimals) {
        tmp[n++] = '0';
    }
    if (counts < 0) {
        out[pos++] = '-';
    }
    while (n > 0u) {
        --n;
        out[pos++] = tmp[n];
        if (n == decimals && decimals) {
            out[pos++] = '.';
        }
    }
    out[pos] = 0;
}

// ---------------------------------------------------------------------------

uint8_t meter_range_lock(meter_range_t *range, const char *text, const char *unit) {
    meter_unit_t u;
    if (!meter_unit_parse(unit, &u) || u.kind == METER_KIND_NONE) {
        return 0;
    }
    range->active = 1;
    range->unit = u;
    range->decimals = meter_text_decimals(text);
    if (range->decimals > 4u) {
        range->decimals = 4u;
    }
    return 1;
}

uint8_t meter_range_render(const meter_range_t *range, int32_t fixed, const char *unit, char out[12]) {
    static const int32_t pow10[5] = {1, 10, 100, 1000, 10000};
    meter_unit_t u;
    int32_t converted;
    int32_t counts;

    if (!range->active || !meter_unit_parse(unit, &u) || u.kind != range->unit.kind) {
        return 0;
    }
    if (!meter_convert(fixed, u.exp3, range->unit.exp3, &converted)) {
        out[0] = 'O';
        out[1] = 'L';
        out[2] = 0;
        return 1;
    }
    counts = div_round(converted, pow10[4 - range->decimals]);
    if (counts > METER_MAX_COUNTS || counts < -METER_MAX_COUNTS) {
        out[0] = counts < 0 ? '-' : 'O';
        out[1] = counts < 0 ? 'O' : 'L';
        out[2] = counts < 0 ? 'L' : 0;
        out[3] = 0;
        return 1;
    }
    meter_format(converted, range->decimals, out);
    return 1;
}

// ---------------------------------------------------------------------------

void meter_stats_reset(meter_stats_t *stats) {
    stats->valid = 0;
    stats->count = 0;
}

static int32_t stats_rescale(int32_t value, int8_t shift_down) {
    int32_t out = value;
    (void)meter_convert(value, 0, shift_down, &out);
    return out;
}

void meter_stats_add(meter_stats_t *stats, int32_t fixed, const char *unit, uint8_t decimals) {
    meter_unit_t u;
    int32_t sample;
    int8_t dec;

    if (!meter_unit_parse(unit, &u)) {
        return;
    }
    if (!stats->valid || stats->unit.kind != u.kind) {
        stats->valid = 1;
        stats->unit = u;
        stats->decimals = decimals > 4u ? 4u : decimals;
        stats->count = 1;
        stats->min = fixed;
        stats->max = fixed;
        stats->avg = (float)fixed;
        return;
    }
    if (u.exp3 > stats->unit.exp3) {
        // Coarser unit seen: move the whole history into it.
        int8_t shift = (int8_t)(u.exp3 - stats->unit.exp3);
        float scale = shift == 1 ? 0.001f : (shift == 2 ? 0.000001f : 0.000000001f);
        stats->min = stats_rescale(stats->min, shift);
        stats->max = stats_rescale(stats->max, shift);
        stats->avg *= scale;
        dec = (int8_t)(stats->decimals + 3 * shift);
        stats->decimals = dec > 4 ? 4u : (uint8_t)dec;
        stats->unit.exp3 = u.exp3;
    }
    if (!meter_convert(fixed, u.exp3, stats->unit.exp3, &sample)) {
        return;
    }
    dec = (int8_t)(decimals + 3 * (stats->unit.exp3 - u.exp3));
    if (dec > 4) {
        dec = 4;
    }
    if (dec > (int8_t)stats->decimals) {
        stats->decimals = (uint8_t)dec;
    }
    if (sample < stats->min) {
        stats->min = sample;
    }
    if (sample > stats->max) {
        stats->max = sample;
    }
    if (stats->count < 60000u) {
        ++stats->count;
    }
    stats->avg += ((float)sample - stats->avg) / (float)stats->count;
}

void meter_stats_format(const meter_stats_t *stats, uint8_t which, char out[12]) {
    int32_t value;
    if (!stats->valid) {
        out[0] = 0;
        return;
    }
    if (which == 0u) {
        value = stats->min;
    } else if (which == 2u) {
        value = stats->max;
    } else {
        float a = stats->avg;
        value = (int32_t)(a >= 0.0f ? a + 0.5f : a - 0.5f);
    }
    meter_format(value, stats->decimals, out);
}

// ---------------------------------------------------------------------------

// Natural logarithm for positive finite floats (|error| < 1e-6 relative).
static float meter_ln(float x) {
    union {
        float f;
        uint32_t u;
    } v = {x};
    int32_t e = (int32_t)((v.u >> 23) & 0xFFu) - 127;
    float m;
    float t;
    float t2;
    float s;

    v.u = (v.u & 0x007FFFFFu) | 0x3F800000u;   // mantissa in [1, 2)
    m = v.f;
    if (m > 1.41421356f) {
        m *= 0.5f;
        ++e;
    }
    t = (m - 1.0f) / (m + 1.0f);
    t2 = t * t;
    s = t * (2.0f + t2 * (0.6666667f + t2 * (0.4f + t2 * (0.2857143f + t2 * 0.2222222f))));
    return s + (float)e * 0.69314718f;
}

uint8_t meter_db(int32_t fixed, const char *unit, uint32_t ref_microvolts, int32_t *centi_db) {
    meter_unit_t u;
    float volts;
    float db;

    if (!meter_unit_parse(unit, &u) || u.kind != METER_KIND_VOLT || fixed <= 0 || !ref_microvolts) {
        return 0;
    }
    volts = (float)fixed / (float)METER_SCALE;
    if (u.exp3 == -1) {
        volts *= 0.001f;
    }
    db = 8.6858896f * (meter_ln(volts) - meter_ln((float)ref_microvolts * 0.000001f));   // 20/ln(10)
    *centi_db = (int32_t)(db >= 0.0f ? db * 100.0f + 0.5f : db * 100.0f - 0.5f);
    return 1;
}

void meter_format_db(int32_t centi_db, char out[12]) {
    char tmp[12];
    uint8_t pos = 0;
    if (centi_db >= 0) {
        out[pos++] = '+';
    }
    meter_format(centi_db * 100, 2, tmp);
    for (uint8_t i = 0; tmp[i] && pos < 11u; ++i) {
        out[pos++] = tmp[i];
    }
    out[pos] = 0;
}

// ---------------------------------------------------------------------------

// Upper bound (mV) of METER_DIODE_SHORT .. METER_DIODE_LED; above is HIGH.
static const uint16_t diode_bounds_mv[] = {100, 450, 950, 1400, 3600};

static uint8_t diode_millivolts(int32_t fixed, const char *unit, int32_t *mv) {
    meter_unit_t u;

    if (!meter_unit_parse(unit, &u) || u.kind != METER_KIND_VOLT) {
        return 0;
    }
    if (!meter_convert(fixed, u.exp3, -1, mv)) {
        *mv = 1000000;   // far above every class
        return 1;
    }
    *mv /= METER_SCALE;   // whole millivolts
    if (*mv < 0) {
        *mv = -*mv;
    }
    return 1;
}

static uint8_t diode_class_of_mv(int32_t mv) {
    uint8_t cls = METER_DIODE_SHORT;
    for (uint8_t i = 0; i < (uint8_t)(sizeof(diode_bounds_mv) / sizeof(diode_bounds_mv[0])); ++i) {
        if (mv < (int32_t)diode_bounds_mv[i]) {
            return cls;
        }
        ++cls;
    }
    return METER_DIODE_HIGH;
}

uint8_t meter_diode_class(int32_t fixed, const char *unit) {
    int32_t mv;
    return diode_millivolts(fixed, unit, &mv) ? diode_class_of_mv(mv) : (uint8_t)METER_DIODE_NONE;
}

uint8_t meter_diode_class_hyst(uint8_t previous, int32_t fixed, const char *unit) {
    int32_t mv;
    uint8_t cls;

    if (!diode_millivolts(fixed, unit, &mv)) {
        return METER_DIODE_NONE;
    }
    cls = diode_class_of_mv(mv);
    if (previous > METER_DIODE_NONE && cls != previous) {
        // Stay in the previous class until the reading is clearly past the
        // boundary, so a value sitting on 0.45 V does not flip every frame.
        if (previous < METER_DIODE_HIGH && mv < (int32_t)diode_bounds_mv[previous - 1u] + METER_DIODE_HYST_MV &&
            mv >= (previous > METER_DIODE_SHORT ? (int32_t)diode_bounds_mv[previous - 2u] - METER_DIODE_HYST_MV : 0)) {
            return previous;
        }
        if (previous == METER_DIODE_HIGH && mv >= (int32_t)diode_bounds_mv[4] - METER_DIODE_HYST_MV) {
            return previous;
        }
    }
    return cls;
}

uint16_t meter_diode_tone_hz(uint8_t diode_class) {
    if (diode_class == METER_DIODE_SCHOTTKY) {
        return 2700;
    }
    if (diode_class == METER_DIODE_SILICON) {
        return 1800;
    }
    if (diode_class == METER_DIODE_DOUBLE) {
        return 1350;
    }
    if (diode_class == METER_DIODE_LED) {
        return 900;
    }
    return 0;
}

uint16_t meter_chirp_step(meter_chirp_t *st, uint8_t cls, uint8_t continuity_beep, uint16_t elapsed_ms,
                          uint8_t *sounding) {
    uint16_t tone = meter_diode_tone_hz(cls);
    uint16_t change = 0;

    if (cls != st->cls) {
        st->cls = cls;
        st->stable_ms = 0;
        st->announced = 0;
    } else if (st->stable_ms < METER_CHIRP_STABLE_MS) {
        st->stable_ms = (uint16_t)(st->stable_ms + elapsed_ms);
    }
    if (tone && !st->announced && !continuity_beep && st->stable_ms >= METER_CHIRP_STABLE_MS) {
        st->announced = 1;
        st->chirp_ms = METER_CHIRP_MS;
        change = tone;
    }
    *sounding = st->chirp_ms ? 1u : 0u;
    if (st->chirp_ms) {
        if (st->chirp_ms > elapsed_ms) {
            st->chirp_ms = (uint16_t)(st->chirp_ms - elapsed_ms);
        } else {
            st->chirp_ms = 0;
            change = METER_CHIRP_RESTORE;
        }
    }
    return change;
}
