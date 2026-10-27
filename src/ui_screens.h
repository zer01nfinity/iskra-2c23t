#pragma once

// Redesigned (engineering-panel) screens for everything except the
// oscilloscope. These functions are pure: they draw from the view structs
// only, so they can be rendered on a host machine for previews.

#include <stdint.h>

typedef enum {
    SCR_MODE_DMM,
    SCR_MODE_SCOPE,
    SCR_MODE_GEN,
} scr_mode_t;

typedef struct {
    uint8_t mode;          // scr_mode_t
    uint8_t battery_pct;
    uint8_t charging;
    uint8_t battery_low;
    uint8_t blink_on;      // low-battery blink phase
    uint8_t gen_active;
    uint8_t sweep_active;
    uint8_t fm_active;
    uint8_t math_active;
    uint8_t fft_kind;      // 0 none, 1 FFT, 2 X-Y, 3 Bode
    uint8_t rec_active;    // multimeter logger recording
} scr_status_t;

typedef enum {
    SCR_ALERT_NONE,
    SCR_ALERT_HIGH_V,
    SCR_ALERT_DANGER_V,
    SCR_ALERT_LIVE_WIRE,
    SCR_ALERT_USE_HI_JACK,
    SCR_ALERT_USE_LO_JACK,
} scr_alert_t;

typedef struct {
    scr_status_t status;
    uint8_t chrome;        // 1 = windowed (header), 0 = immersive
    uint8_t show_softkeys;
    uint8_t mode;          // multimeter mode index (0..12)
    const char *value;     // reading text ("12.345", "OPEN", "-----")
    const char *unit;      // "V", "KOHM", ...
    uint8_t hold;
    uint8_t rel;
    const char *rel_ref;   // reference text when rel is on (may be NULL)
    uint8_t auto_range;
    uint8_t alert;         // scr_alert_t
    uint8_t stats_valid;
    const char *stat_min;
    const char *stat_avg;
    const char *stat_max;
    uint16_t stat_count;
    const char *stat_unit;   // driver unit of the statistics ("V", "MV", ...)
    uint8_t range_locked;    // software range lock active
    uint8_t range_lockable;  // CH1 would lock the current range
    uint8_t continuity;      // diode/continuity test: short detected
    uint8_t diode_class;     // meter_diode_t
    uint8_t db_valid;        // AC voltage: dB readouts available
    const char *dbv;
    const char *dbu;
    uint8_t dev_valid;       // REL on: deviation from the reference in %
    const char *dev;         // "+1.23%"
    const char *tol;         // sorting tolerance ("5%"), NULL when sorting is off
    uint8_t sort;            // dmm_sort_t verdict against `tol`
    uint8_t tol_hint;        // left/right change the tolerance (REL on)
    uint8_t eseries_valid;   // resistance: nearest standard values
    const char *e24;         // "4.7k"
    const char *e96;         // "4.64k"
    uint8_t band_count;      // E24 colour code, 0 when not drawable
    const uint8_t *bands;    // RES_COLOR_* (dmm_tools.h)
    uint8_t breaks_valid;    // continuity catcher armed (a short was seen)
    uint16_t breaks;         // short -> open changes since the last reset
} scr_dmm_view_t;

typedef int16_t (*scr_wave_fn_t)(uint16_t point, uint16_t width, int16_t center, int16_t amp);

typedef struct {
    scr_status_t status;
    uint8_t chrome;
    uint8_t show_softkeys;
    uint8_t wave;              // SIGGEN_WAVE_*
    uint8_t running;
    uint8_t param;             // selected parameter (0 wave, 1 freq, 2 duty, 3 amp)
    uint8_t edit_pos;          // selected digit (0..3) or 4 = unit
    char freq_digits[5];
    uint8_t freq_unit;         // 0 Hz, 1 kHz, 2 MHz
    uint8_t duty_enabled;
    char duty_digits[4];
    char amp_digits[3];        // tenths of a volt, e.g. "33" -> 3.3 V
    const char *arb_name;      // arbitrary waveform file name (or NULL)
    const char *arb_points;    // e.g. "1024" (or NULL)
    scr_wave_fn_t preview;     // waveform preview sampler
    // sweep / FM dialog
    uint8_t sweep_menu;
    uint8_t sweep_row;
    uint8_t sweep_edit;
    uint8_t sweep_edit_index;
    uint8_t sweep_mode;
    char sweep_ms[5];
    char sweep_start[5];
    uint8_t sweep_start_unit;
    char sweep_stop[5];
    uint8_t sweep_stop_unit;
    uint8_t fm_mode;
    uint8_t fm_source;
    char fm_freq[5];
    uint8_t fm_unit;
} scr_gen_view_t;

typedef struct {
    scr_status_t status;
    uint8_t selected;          // 0..3
} scr_menu_view_t;

typedef struct {
    scr_status_t status;
    uint8_t selected;          // 0..5 (info row is not selectable)
    uint8_t beep_level;
    uint8_t brightness_level;
    uint8_t startup_screen;    // SETTINGS_START_*
    uint8_t sleep_mode;
    uint8_t language;
    const char *version;
    const char *hw_target;
} scr_settings_view_t;

typedef struct {
    uint8_t state;             // FW_UPDATE_STATE_*
    uint8_t error;             // FW_UPDATE_ERR_*
    uint32_t kbytes;
} scr_fw_view_t;

// --- header / status ---
void scr_header(const scr_status_t *status, const char *title, uint16_t accent);
void scr_header_status_only(const scr_status_t *status);
void scr_micro_status(const scr_status_t *status, const char *title, uint16_t accent);
uint16_t scr_mode_accent(uint8_t mode);
const char *scr_mode_title(uint8_t mode);

// --- multimeter ---
void scr_dmm(const scr_dmm_view_t *v);          // whole screen
void scr_dmm_panel(const scr_dmm_view_t *v);    // reading panel only
void scr_dmm_softkeys(const scr_dmm_view_t *v);

// --- signal generator ---
void scr_gen(const scr_gen_view_t *v);          // whole screen
void scr_gen_preview(const scr_gen_view_t *v);  // wave title + preview + output block
void scr_gen_params(const scr_gen_view_t *v);   // parameter chips (softkey row)
void scr_gen_sweep_menu(const scr_gen_view_t *v);

// --- menu / settings ---
void scr_menu(const scr_menu_view_t *v);
void scr_settings(const scr_settings_view_t *v);

typedef struct {
    uint8_t state;             // 1 confirm, 2 saving, 3 result
    uint8_t result;            // boot_export_result_t
    uint8_t percent;
    const char *file_name;
} scr_boot_export_view_t;

// --- overlays ---
void scr_fw_overlay(const scr_fw_view_t *v);
void scr_boot_export_overlay(const scr_boot_export_view_t *v);
// state: 0 saving, 1 ok, 2 error, 3 recording; title: 0 screenshot, 1 data log
void scr_screenshot_overlay(uint8_t state, uint8_t title);

// --- shared helpers ---
void scr_fill_background(void);
