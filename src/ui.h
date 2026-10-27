#pragma once

#include <stdint.h>

void ui_init(void);
void ui_handle_keys(uint32_t events);
void ui_tick(uint32_t elapsed_ms);
void ui_set_load_sample(uint32_t active_ticks, uint32_t idle_ticks);
void ui_dmm_measurement_updated(void);
void ui_note_runtime_settings(void);
uint8_t ui_consume_beep_preview(void);
uint8_t ui_auto_sleep_due(void);
uint8_t ui_diode_beep_enabled(void);
uint8_t ui_live_beep_enabled(void);
void ui_set_live_wire_detected(uint8_t detected);

// ---- remote control API (USB serial commands, see src/remote.c) ----
// Screens: X(id, remote name).
#define UI_REMOTE_SCREEN_LIST(X) \
    X(DMM, "DMM")                \
    X(SCOPE, "SCOPE")            \
    X(GEN, "GEN")                \
    X(MENU, "MENU")              \
    X(SETTINGS, "SETTINGS")

typedef enum {
#define UI_REMOTE_SCREEN_ENUM(id, name) UI_REMOTE_##id,
    UI_REMOTE_SCREEN_LIST(UI_REMOTE_SCREEN_ENUM)
#undef UI_REMOTE_SCREEN_ENUM
    UI_REMOTE_SCREEN_COUNT,
} ui_remote_screen_t;

// Result of a remote action; remote.c turns each into an "ERR ..." reply.
typedef enum {
    UI_REMOTE_OK,
    UI_REMOTE_E_RANGE,      // value outside what the hardware supports
    UI_REMOTE_E_STATE,      // not possible on the current screen / in this mode
    UI_REMOTE_E_BUSY,       // the generator is owned by a running Bode sweep
    UI_REMOTE_E_STORAGE,    // the internal drive is busy or full
} ui_remote_status_t;

typedef struct {
    uint8_t valid;          // a reading (live or held) is shown
    uint8_t numeric;        // `value` is a number in `unit`
    uint8_t mode;           // DMM_MODE_* (dmm_modes.h)
    const char *value;      // what the screen shows: held, relative or range-locked value
    const char *unit;       // driver unit of `value`, e.g. "V", "MV", "KOHM"
    const char *raw;        // live chip digits regardless of HOLD/REL/LOCK
    const char *raw_unit;
    uint8_t hold;
    uint8_t rel;
    uint8_t range_locked;
    uint8_t hazard;         // 0 none, 1 warning (>= 30 V), 2 dangerous voltage
} ui_remote_meter_t;

typedef struct {
    uint8_t valid;
    uint16_t count;
    const char *unit;
    char min[12];
    char avg[12];
    char max[12];
} ui_remote_stats_t;

typedef struct {
    uint8_t wave;           // SIGGEN_WAVE_*
    uint32_t freq_hz;
    uint8_t duty_percent;
    uint8_t amp_tenths_v;
    uint8_t output_on;
    uint8_t sweep_mode;
    uint8_t fm_mode;
} ui_remote_gen_t;

enum { UI_REMOTE_FLAG_HOLD, UI_REMOTE_FLAG_REL, UI_REMOTE_FLAG_LOCK };

enum {
    UI_REMOTE_GEN_WAVE = 1u << 0,
    UI_REMOTE_GEN_FREQ = 1u << 1,
    UI_REMOTE_GEN_DUTY = 1u << 2,
    UI_REMOTE_GEN_AMP = 1u << 3,
    UI_REMOTE_GEN_OUTPUT = 1u << 4,
};

typedef struct {
    uint8_t load_pct;           // main-loop busy time, smoothed
    uint8_t load_peak_pct;
    uint16_t render_ms_x10;     // last screen render
    uint16_t frame_ms_x10;      // interval between captured scope frames (0 off the scope)
    uint16_t battery_mv;
    uint8_t battery_pct;
    uint8_t charging;
} ui_remote_system_t;

typedef struct {
    uint8_t active;
    uint16_t interval_s;
    uint32_t samples;       // since the recording started
    uint16_t files;         // LOG_nn.CSV files saved by this recording
} ui_remote_log_t;

void ui_remote_activity(void);                    // a command arrived: keeps the meter awake
// Counts multimeter readings; MEAS:STREAM sends a line whenever it changes.
uint16_t ui_remote_meter_seq(void);
uint8_t ui_remote_screen(void);
void ui_remote_set_screen(uint8_t screen);        // ui_remote_screen_t
void ui_remote_meter(ui_remote_meter_t *out);
ui_remote_status_t ui_remote_set_meter_mode(uint8_t mode);   // switches to the multimeter if needed
void ui_remote_stats(ui_remote_stats_t *out);
void ui_remote_stats_reset(void);
// Sets HOLD / REL / range LOCK to `on`.
ui_remote_status_t ui_remote_meter_flag(uint8_t flag, uint8_t on);
void ui_remote_gen(ui_remote_gen_t *out);
ui_remote_status_t ui_remote_set_gen(const ui_remote_gen_t *in, uint8_t fields);   // UI_REMOTE_GEN_* mask
ui_remote_status_t ui_remote_scope_run(uint8_t run);
uint8_t ui_remote_scope_running(void);
// Waveform CSV of the last captured frame (oscilloscope screen only).
uint8_t ui_remote_wave_begin(uint32_t *size);
uint8_t ui_remote_wave_read(uint32_t offset, uint8_t *dst, uint16_t len);
void ui_remote_system(ui_remote_system_t *out);
void ui_remote_log(ui_remote_log_t *out);
ui_remote_status_t ui_remote_log_start(uint16_t interval_s);   // multimeter screen only
ui_remote_status_t ui_remote_log_stop(void);                    // saves LOG_nn.CSV
// Bode results as CSV; 0 when no point was measured.
uint8_t ui_remote_bode_begin(uint32_t *size);
uint8_t ui_remote_bode_read(uint32_t offset, uint8_t *dst, uint16_t len);
// Multimeter extras: deviation from REL, sorting, standard values, breaks.
typedef struct {
    uint8_t tol_step;       // 0 = sorting off
    char tol[6];            // "5%" / "OFF"
    uint8_t dev_valid;
    char dev[10];           // "+1.23%"
    uint8_t sort;           // 0 none, 1 pass, 2 low, 3 high
    uint8_t eseries_valid;
    char e24[8];
    char e96[8];
    uint8_t breaks_armed;
    uint16_t breaks;
} ui_remote_tools_t;

void ui_remote_tools(ui_remote_tools_t *out);
// Sorting tolerance in tenths of a percent: 0 (off), 5, 10, 20, 50, 100, 200.
ui_remote_status_t ui_remote_set_tolerance(uint16_t tenths_pct);

// Arbitrary waveform upload: ARB:LOAD <n>, ARB:DATA <hex>..., ARB:END.
typedef struct {
    uint16_t count;         // samples of the loaded waveform, 0 none
    uint8_t from_usb;       // uploaded over USB rather than read from a CSV file
    uint16_t pending;       // samples still expected by an upload in progress
} ui_remote_arb_t;

ui_remote_status_t ui_remote_arb_begin(uint16_t count);
ui_remote_status_t ui_remote_arb_data(const uint8_t *samples, uint16_t count);
ui_remote_status_t ui_remote_arb_end(void);     // the generator switches to the uploaded waveform
ui_remote_status_t ui_remote_arb_save(uint8_t *index);   // ARB_nn.CSV on the drive
void ui_remote_arb(ui_remote_arb_t *out);
const char *ui_remote_version(void);
const char *ui_remote_hw(void);
