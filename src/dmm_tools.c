#include "dmm_tools.h"

static const uint8_t e24[24] = {
    10, 11, 12, 13, 15, 16, 18, 20, 22, 24, 27, 30, 33, 36, 39, 43, 47, 51, 56, 62, 68, 75, 82, 91,
};

static const uint16_t e96[96] = {
    100, 102, 105, 107, 110, 113, 115, 118, 121, 124, 127, 130, 133, 137, 140, 143, 147, 150, 154, 158,
    162, 165, 169, 174, 178, 182, 187, 191, 196, 200, 205, 210, 215, 221, 226, 232, 237, 243, 249, 255,
    261, 267, 274, 280, 287, 294, 301, 309, 316, 324, 332, 340, 348, 357, 365, 374, 383, 392, 402, 412,
    422, 432, 442, 453, 464, 475, 487, 499, 511, 523, 536, 549, 562, 576, 590, 604, 619, 634, 649, 665,
    681, 698, 715, 732, 750, 768, 787, 806, 825, 845, 866, 887, 909, 931, 953, 976,
};

static uint16_t series_value(uint8_t series, uint8_t i) {
    return series == ESERIES_E96 ? e96[i] : (uint16_t)(e24[i] * 10u);
}

uint8_t eseries_nearest(uint8_t series, int32_t fixed, int8_t exp3, eseries_match_t *out) {
    uint32_t v;
    int8_t exp10;
    uint8_t count = series == ESERIES_E96 ? 96u : 24u;
    uint16_t best = 0;
    uint32_t best_hi = 1;   // nearest by ratio: best_hi / best_lo >= 1, compared crosswise
    uint32_t best_lo = 0;

    if (fixed <= 0 || exp3 < -1 || exp3 > 3) {
        return 0;
    }
    // v * 10^exp10 ohms, normalised to five significant digits (10000..99999)
    v = (uint32_t)fixed;
    exp10 = (int8_t)(-4 + 3 * exp3);
    while (v >= 100000u) {
        v = (v + 5u) / 10u;
        ++exp10;
    }
    while (v < 10000u) {
        v *= 10u;
        --exp10;
    }
    // compare with the series in the same decade (x100) and the next decade's first value
    for (uint8_t i = 0; i <= count; ++i) {
        uint32_t c = i < count ? (uint32_t)series_value(series, i) * 100u : 100000u;
        uint32_t hi = v > c ? v : c;
        uint32_t lo = v > c ? c : v;
        if (!best_lo || (uint64_t)hi * best_lo < (uint64_t)best_hi * lo) {
            best_hi = hi;
            best_lo = lo;
            best = (uint16_t)(i < count ? series_value(series, i) : 1000u);
        }
    }
    {
        int32_t std = (int32_t)best * 100;   // same scale as v
        int32_t diff = (int32_t)v - std;
        out->error_pm = (int16_t)((diff * 1000 + (diff >= 0 ? std / 2 : -std / 2)) / std);
    }
    // best is 100..1000 in units of 10^(exp10 + 2)
    exp10 = (int8_t)(exp10 + 2);
    if (best == 1000u) {
        best = 100u;
        ++exp10;
    }
    if (exp10 < -3) {   // below 0.1 ohm: lead resistance, not a resistor
        return 0;
    }
    out->mant = best;
    out->exp10 = exp10;
    // multiplier band: value = digits * 10^m
    if (series == ESERIES_E96) {
        int8_t m = exp10;
        out->band_count = 5;
        out->bands[0] = (uint8_t)(best / 100u);
        out->bands[1] = (uint8_t)((best / 10u) % 10u);
        out->bands[2] = (uint8_t)(best % 10u);
        out->bands[3] = m >= 0 ? (uint8_t)m : (m == -1 ? RES_COLOR_GOLD : RES_COLOR_SILVER);
        out->bands[4] = RES_COLOR_BROWN;
        if (m < -2 || m > 9) {
            out->band_count = 0;
        }
    } else {
        int8_t m = (int8_t)(exp10 + 1);
        out->band_count = 4;
        out->bands[0] = (uint8_t)(best / 100u);
        out->bands[1] = (uint8_t)((best / 10u) % 10u);
        out->bands[2] = m >= 0 ? (uint8_t)m : (m == -1 ? RES_COLOR_GOLD : RES_COLOR_SILVER);
        out->bands[3] = RES_COLOR_GOLD;
        if (m < -2 || m > 9) {
            out->band_count = 0;
        }
    }
    return 1;
}

void eseries_format(const eseries_match_t *m, uint8_t series, char out[8]) {
    // value = mant * 10^exp10; pick the prefix so the integer part has 1..3 digits
    static const char prefixes[] = {0, 'k', 'M', 'G'};
    int8_t e = (int8_t)(m->exp10 + 2);   // position of the first digit (10^e)
    int8_t p = 0;
    char digits[3];
    uint8_t sig = series == ESERIES_E96 ? 3u : 2u;
    uint8_t n = 0;
    int8_t int_digits;

    digits[0] = (char)('0' + m->mant / 100u);
    digits[1] = (char)('0' + (m->mant / 10u) % 10u);
    digits[2] = (char)('0' + m->mant % 10u);
    if (sig == 3u && digits[2] == '0') {
        sig = 2;
    }
    if (sig == 2u && digits[1] == '0') {
        sig = 1;
    }
    while (e >= 3 && p < 3) {
        e = (int8_t)(e - 3);
        ++p;
    }
    int_digits = (int8_t)(e + 1);   // 1..3, or <= 0 for values below 1
    if (int_digits <= 0) {
        out[n++] = '0';
        out[n++] = '.';
        for (int8_t z = int_digits; z < 0; ++z) {
            out[n++] = '0';
        }
        for (uint8_t i = 0; i < sig; ++i) {
            out[n++] = digits[i];
        }
    } else {
        for (int8_t i = 0; i < int_digits; ++i) {
            out[n++] = (uint8_t)i < sig ? digits[i] : '0';
        }
        if ((uint8_t)int_digits < sig) {
            out[n++] = '.';
            for (uint8_t i = (uint8_t)int_digits; i < sig; ++i) {
                out[n++] = digits[i];
            }
        }
    }
    if (prefixes[p]) {
        out[n++] = prefixes[p];
    }
    out[n] = 0;
}

uint8_t dmm_rel_percent(int32_t value, int32_t ref, int32_t *centi_pct) {
    // single precision is plenty for 0.01 % and the FPU divides it in hardware
    // (the firmware has no 64-bit integer division)
    float d;
    if (ref == 0) {
        return 0;
    }
    d = (float)(value - ref) * 10000.0f / (float)ref;
    if (d > 99999.0f || d < -99999.0f) {
        return 0;
    }
    *centi_pct = (int32_t)(d >= 0.0f ? d + 0.5f : d - 0.5f);
    return 1;
}

void dmm_format_percent(int32_t centi_pct, char out[10]) {
    uint32_t a = (uint32_t)(centi_pct < 0 ? -centi_pct : centi_pct);
    uint8_t n = 0;
    char tmp[6];
    uint8_t k = 0;
    uint32_t whole;
    uint8_t decimals = a >= 10000u ? 0u : (a >= 1000u ? 1u : 2u);

    out[n++] = centi_pct < 0 ? '-' : '+';
    if (decimals == 1u) {
        a = (a + 5u) / 10u;
    } else if (decimals == 0u) {
        a = (a + 50u) / 100u;
    }
    whole = decimals == 2u ? a / 100u : (decimals == 1u ? a / 10u : a);
    do {
        tmp[k++] = (char)('0' + whole % 10u);
        whole /= 10u;
    } while (whole && k < sizeof(tmp));
    while (k) {
        out[n++] = tmp[--k];
    }
    if (decimals == 2u) {
        out[n++] = '.';
        out[n++] = (char)('0' + (a / 10u) % 10u);
        out[n++] = (char)('0' + a % 10u);
    } else if (decimals == 1u) {
        out[n++] = '.';
        out[n++] = (char)('0' + a % 10u);
    }
    out[n++] = '%';
    out[n] = 0;
}

static const uint16_t tol_steps[DMM_TOL_COUNT] = {0, 50, 100, 200, 500, 1000, 2000};

uint16_t dmm_tol_centi_pct(uint8_t step) {
    return step < DMM_TOL_COUNT ? tol_steps[step] : 0u;
}

void dmm_tol_format(uint8_t step, char out[6]) {
    uint16_t t = dmm_tol_centi_pct(step);
    uint8_t n = 0;
    if (!t) {
        out[0] = 'O';
        out[1] = 'F';
        out[2] = 'F';
        out[3] = 0;
        return;
    }
    if (t < 100u) {
        out[n++] = '0';
        out[n++] = '.';
        out[n++] = (char)('0' + t / 10u);
    } else {
        uint16_t w = (uint16_t)(t / 100u);
        if (w >= 10u) {
            out[n++] = (char)('0' + w / 10u);
        }
        out[n++] = (char)('0' + w % 10u);
    }
    out[n++] = '%';
    out[n] = 0;
}

dmm_sort_t dmm_sort_verdict(int32_t centi_pct, uint16_t tol_centi_pct) {
    if (!tol_centi_pct) {
        return DMM_SORT_NONE;
    }
    if (centi_pct > (int32_t)tol_centi_pct) {
        return DMM_SORT_HIGH;
    }
    if (centi_pct < -(int32_t)tol_centi_pct) {
        return DMM_SORT_LOW;
    }
    return DMM_SORT_PASS;
}

void dmm_cont_catch_reset(dmm_cont_catch_t *c) {
    c->armed = 0;
    c->shorted = 0;
    c->breaks = 0;
}

uint8_t dmm_cont_catch_step(dmm_cont_catch_t *c, uint8_t shorted) {
    uint8_t new_break = 0;
    if (shorted) {
        c->armed = 1;
    } else if (c->armed && c->shorted) {
        if (c->breaks < 9999u) {
            ++c->breaks;
        }
        new_break = 1;
    }
    c->shorted = shorted ? 1u : 0u;
    return new_break;
}
