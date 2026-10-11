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
typedef enum {
    UI_REMOTE_DMM,
    UI_REMOTE_SCOPE,
    UI_REMOTE_GEN,
    UI_REMOTE_MENU,
    UI_REMOTE_SETTINGS,
} ui_remote_screen_t;

typedef struct {
    uint8_t valid;          // a real numeric or status reading is available
    uint8_t numeric;
    uint8_t mode;           // multimeter function index (0..12)
    const char *value;      // chip digits, e.g. "12.345" or "OPEN"
    const char *unit;       // driver unit, e.g. "V", "MV", "KOHM"
    uint8_t hold;
    uint8_t rel;
    uint8_t range_locked;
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

uint8_t ui_remote_screen(void);
void ui_remote_set_screen(uint8_t screen);        // UI_REMOTE_DMM/SCOPE/GEN/MENU/SETTINGS
void ui_remote_meter(ui_remote_meter_t *out);
uint8_t ui_remote_set_meter_mode(uint8_t mode);   // switches to the multimeter if needed
void ui_remote_stats(ui_remote_stats_t *out);
void ui_remote_stats_reset(void);
enum { UI_REMOTE_FLAG_HOLD, UI_REMOTE_FLAG_REL, UI_REMOTE_FLAG_LOCK };
// Sets HOLD / REL / range LOCK; returns 1 when the flag ends up in the requested state.
uint8_t ui_remote_meter_flag(uint8_t flag, uint8_t on);
void ui_remote_gen(ui_remote_gen_t *out);
uint8_t ui_remote_set_gen(const ui_remote_gen_t *in, uint8_t fields);   // UI_REMOTE_GEN_* mask
void ui_remote_scope_run(uint8_t run);
uint8_t ui_remote_scope_running(void);
// Waveform CSV of the last captured frame (oscilloscope screen only).
uint8_t ui_remote_wave_begin(uint32_t *size);
uint8_t ui_remote_wave_read(uint32_t offset, uint8_t *dst, uint16_t len);
void ui_remote_refresh(void);
const char *ui_remote_version(void);
const char *ui_remote_hw(void);

enum {
    UI_REMOTE_GEN_WAVE = 1u << 0,
    UI_REMOTE_GEN_FREQ = 1u << 1,
    UI_REMOTE_GEN_DUTY = 1u << 2,
    UI_REMOTE_GEN_AMP = 1u << 3,
    UI_REMOTE_GEN_OUTPUT = 1u << 4,
};
