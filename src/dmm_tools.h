#pragma once

// Pure helpers behind the engineering extras of the multimeter screen
// (host-testable, no hardware): nearest E24/E96 resistor value with its colour
// bands, the relative deviation from the REL reference, the pass/fail verdict
// for component sorting and the intermittent-continuity catcher.
//
// Values are "fixed units" as in meter.h: the shown number times 10000 in the
// unit given by exp3 (power of 1000: kOhm = 1, MOhm = 2).

#include <stdint.h>

enum {
    ESERIES_E24 = 24,
    ESERIES_E96 = 96,
    ESERIES_BANDS_MAX = 5,
};

// Resistor colour code: 0..9 black..white, then the multiplier-only colours.
enum {
    RES_COLOR_BLACK, RES_COLOR_BROWN, RES_COLOR_RED, RES_COLOR_ORANGE, RES_COLOR_YELLOW,
    RES_COLOR_GREEN, RES_COLOR_BLUE, RES_COLOR_VIOLET, RES_COLOR_GREY, RES_COLOR_WHITE,
    RES_COLOR_GOLD, RES_COLOR_SILVER,
};

typedef struct {
    uint16_t mant;     // three significant digits, 100..999 (E24 values end in 0)
    int8_t exp10;      // value in ohms = mant * 10^exp10
    int16_t error_pm;  // (measured - standard) / standard, per mille, rounded
    uint8_t band_count;
    uint8_t bands[ESERIES_BANDS_MAX];   // digits, multiplier, tolerance (gold 5% / brown 1%)
} eseries_match_t;

// Nearest standard value of `series` (24 or 96) to a positive resistance.
// Returns 0 when the value is not usable (<= 0, or below 0.1 ohm).
uint8_t eseries_nearest(uint8_t series, int32_t fixed, int8_t exp3, eseries_match_t *out);
// Value as text with an SI prefix: "4.7k", "475", "1M", "10.2". `out` needs 8 bytes.
void eseries_format(const eseries_match_t *m, uint8_t series, char out[8]);

// (value - ref) / ref in hundredths of a percent, both in the same unit.
// Returns 0 when ref is zero or the result does not fit (|d| > 999.99 %).
uint8_t dmm_rel_percent(int32_t value, int32_t ref, int32_t *centi_pct);
// "+1.23%", "-0.50%", "+12.3%", "+250%". `out` needs 10 bytes.
void dmm_format_percent(int32_t centi_pct, char out[10]);

// Component sorting tolerance steps (percent): off, 0.5, 1, 2, 5, 10, 20.
enum { DMM_TOL_COUNT = 7 };
uint16_t dmm_tol_centi_pct(uint8_t step);   // 0 for "off"
// "OFF", "0.5%", "5%". `out` needs 6 bytes.
void dmm_tol_format(uint8_t step, char out[6]);

typedef enum {
    DMM_SORT_NONE,
    DMM_SORT_PASS,
    DMM_SORT_LOW,
    DMM_SORT_HIGH,
} dmm_sort_t;

dmm_sort_t dmm_sort_verdict(int32_t centi_pct, uint16_t tol_centi_pct);

// Intermittent continuity: after the first short, every short -> open change
// counts as a break (a crack, a bad crimp, a loose contact under vibration).
// Fed once per meter reading, so a dropout shorter than one reading can slip
// through; the meter's own beeper is not sampled for this.
typedef struct {
    uint8_t armed;     // a short has been seen since the reset
    uint8_t shorted;
    uint16_t breaks;
} dmm_cont_catch_t;

void dmm_cont_catch_reset(dmm_cont_catch_t *c);
// Feed one reading. Returns 1 when this reading started a new break.
uint8_t dmm_cont_catch_step(dmm_cont_catch_t *c, uint8_t shorted);
