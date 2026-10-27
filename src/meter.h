#pragma once

// Pure multimeter helpers (no hardware access, host-testable):
// unit parsing, software range lock, prefix-aware statistics, dB readouts and
// diode classification. Values are "fixed units": the shown number multiplied
// by METER_SCALE (= DMM_VALUE_SCALE) in the reported unit including its prefix.

#include <stdint.h>

enum {
    METER_SCALE = 10000,
    METER_MAX_COUNTS = 9999,
};

typedef enum {
    METER_KIND_NONE,
    METER_KIND_VOLT,
    METER_KIND_AMP,
    METER_KIND_OHM,
    METER_KIND_FARAD,
    METER_KIND_DEG,
} meter_kind_t;

typedef struct {
    uint8_t kind;   // meter_kind_t
    int8_t exp3;    // power of 1000 relative to the base unit (mV = -1, kOhm = +1)
} meter_unit_t;

// Parse a driver unit string ("V", "MV", "KOHM", "UF", ...). Returns 0 if unknown.
uint8_t meter_unit_parse(const char *unit, meter_unit_t *out);
// Driver unit string for a kind/exponent pair (inverse of meter_unit_parse).
const char *meter_unit_name(meter_unit_t unit);
// Number of digits after the decimal point in a reading text.
uint8_t meter_text_decimals(const char *text);
// Convert fixed units between prefixes. Returns 0 on overflow.
uint8_t meter_convert(int32_t fixed, int8_t from_exp3, int8_t to_exp3, int32_t *out);
// Format fixed units with exactly `decimals` digits after the point (0..4), rounded.
void meter_format(int32_t fixed, uint8_t decimals, char out[12]);

// ---- software range lock -------------------------------------------------
typedef struct {
    uint8_t active;
    meter_unit_t unit;
    uint8_t decimals;
} meter_range_t;

// Lock to the unit/decimals of the given reading. Returns 0 if not lockable.
uint8_t meter_range_lock(meter_range_t *range, const char *text, const char *unit);
// Render a live reading in the locked range: converted text or "OL" (overload).
// Returns 0 when the reading cannot be shown in this range (different quantity).
uint8_t meter_range_render(const meter_range_t *range, int32_t fixed, const char *unit, char out[12]);

// ---- statistics ----------------------------------------------------------
typedef struct {
    uint8_t valid;
    meter_unit_t unit;     // unit the statistics are kept in (coarsest seen)
    uint8_t decimals;      // display decimals in `unit`
    uint16_t count;
    int32_t min;
    int32_t max;
    float avg;
} meter_stats_t;

void meter_stats_reset(meter_stats_t *stats);
// Add a sample. A change of quantity (e.g. V -> Ohm) restarts the statistics.
void meter_stats_add(meter_stats_t *stats, int32_t fixed, const char *unit, uint8_t decimals);
// Format min/avg/max (index 0..2) in the statistics unit.
void meter_stats_format(const meter_stats_t *stats, uint8_t which, char out[12]);

// ---- decibels ------------------------------------------------------------
// 20*log10(V / ref) in hundredths of a dB for a voltage reading. Returns 0 if
// the reading is not a positive voltage.
uint8_t meter_db(int32_t fixed, const char *unit, uint32_t ref_microvolts, int32_t *centi_db);
void meter_format_db(int32_t centi_db, char out[12]);

// ---- diode test ----------------------------------------------------------
typedef enum {
    METER_DIODE_NONE,      // no numeric voltage
    METER_DIODE_SHORT,     // < 0.10 V
    METER_DIODE_SCHOTTKY,  // 0.10 .. 0.45 V
    METER_DIODE_SILICON,   // 0.45 .. 0.95 V
    METER_DIODE_DOUBLE,    // 0.95 .. 1.40 V (two junctions / darlington)
    METER_DIODE_LED,       // 1.40 .. 3.60 V
    METER_DIODE_HIGH,      // above 3.6 V
} meter_diode_t;

uint8_t meter_diode_class(int32_t fixed, const char *unit);
// Same, but keeps `previous` while the reading is within METER_DIODE_HYST_MV
// of the boundary it would cross (for the class chirp).
enum { METER_DIODE_HYST_MV = 30 };
uint8_t meter_diode_class_hyst(uint8_t previous, int32_t fixed, const char *unit);
// Buzzer pitch for a diode class (Hz), 0 = silent.
uint16_t meter_diode_tone_hz(uint8_t diode_class);

// "Pitched chirp once per newly connected diode": a class that stays stable
// for METER_CHIRP_STABLE_MS is announced by a METER_CHIRP_MS tone, once, and
// never over the continuity beeper.
enum {
    METER_CHIRP_STABLE_MS = 160,
    METER_CHIRP_MS = 110,
    METER_CHIRP_RESTORE = 0xFFFFu,   // meter_chirp_step: back to the default tone
};
typedef struct {
    uint8_t cls;            // class seen last step (feed it to meter_diode_class_hyst)
    uint8_t announced;
    uint16_t stable_ms;
    uint16_t chirp_ms;      // remaining chirp time
} meter_chirp_t;
// Returns the tone to switch the buzzer to (Hz), METER_CHIRP_RESTORE, or 0 for
// no change; *sounding is 1 while the chirp plays.
uint16_t meter_chirp_step(meter_chirp_t *st, uint8_t cls, uint8_t continuity_beep, uint16_t elapsed_ms,
                          uint8_t *sounding);
