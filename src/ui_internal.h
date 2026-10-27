#pragma once

// Internal interface shared by the UI modules (src/ui*.c): common types,
// layout constants, the UI state and the functions one module calls in
// another. Not for use outside the UI; the public API is ui.h.

#include "ui.h"
#include "board.h"
#include "dmm.h"
#include "dmm_modes.h"
#include "display.h"
#include "fw_update.h"
#include "hw.h"
#include "screenshot.h"
#include "settings.h"
#include "siggen.h"
#include "scope.h"
#include "usb_msc.h"
#include "bootloader.h"
#include "fft.h"
#include "arb_csv.h"
#include "app_config.h"
#include "i18n.h"
#include "meter.h"
#include "theme.h"
#include "ui_screens.h"
#include "text.h"
#include "dmm_log.h"
#include "dmm_tools.h"
#include <stdint.h>


#define GEN_DEFAULT_AMP_TENTHS 33u
#define GEN_DEFAULT_DUTY_PERCENT 50u
#define GEN_DEFAULT_FREQ_HZ 1000u
#define GEN_DEFAULT_FREQ_UNIT 0u
#define GEN_MIN_FREQ_HZ 1u
#define GEN_MAX_FREQ_HZ 2000000u
#define GEN_DEFAULT_PARAM 1u
#define UI_PARAM_ROW_X 7u
#define UI_PARAM_CHIP_W 72u
#define UI_PARAM_CHIP_GAP 6u
#define GEN_PARAM_ROW_X UI_PARAM_ROW_X
#define GEN_PARAM_CHIP_W UI_PARAM_CHIP_W
#define GEN_PARAM_CHIP_GAP UI_PARAM_CHIP_GAP
#define GEN_OUTPUT_X (GEN_PARAM_ROW_X + (GEN_PARAM_CHIP_W + GEN_PARAM_CHIP_GAP) * 3u)
#define GEN_OUTPUT_W GEN_PARAM_CHIP_W
#define GEN_FREQ_EDIT_DIGITS 4u
#define GEN_FREQ_EDIT_UNIT 4u
#define GEN_FREQ_UNIT_COUNT 3u
#define GEN_DUTY_EDIT_DIGITS 3u
#define GEN_AMP_EDIT_DIGITS 2u
#ifndef FIRMWARE_VERSION_TEXT
#define FIRMWARE_VERSION_TEXT "dev"   // the Makefile passes VERSION
#endif
#define SCOPE_ZERO_STEP 3
#define SCOPE_H_POS_LIMIT 120
#define SCOPE_V_POS_LIMIT 120
#define SCOPE_X_DIVS 12u
#define SCOPE_Y_DIVS 8u
#define SCOPE_TIMEBASE_DEFAULT 4u
#define SCOPE_AUTO_TIMEBASE_MAX 17u
#define SCOPE_AUTO_HALFPERIOD_MIN 5u
#define SCOPE_AUTO_HALFPERIOD_MAX 60u
#define SCOPE_AUTO_Y_TARGET_MIN 72u
#define SCOPE_AUTO_Y_TARGET_MAX 176u
#define SCOPE_AUTO_Y_CLIP_LOW 8u
#define SCOPE_AUTO_Y_CLIP_HIGH 247u
#define SCOPE_MOVE_SEL_CHANNEL 0u
#define SCOPE_MOVE_SEL_Y 1u
#define SCOPE_MOVE_SEL_X 2u
#define SCOPE_MOVE_SEL_ZERO 3u
#define SCOPE_CURSOR_MENU_DELTA 0u
#define SCOPE_CURSOR_MENU_MODE 1u
#define SCOPE_CURSOR_MENU_FIRST 2u
#define SCOPE_CURSOR_MENU_SECOND 3u
#define SCOPE_CURSOR_MENU_COUNT 4u
#define SCOPE_MEASURE_MENU_CH1 0u
#define SCOPE_MEASURE_MENU_VALUE 1u
#define SCOPE_MEASURE_MENU_CH2 2u
#define SCOPE_MEASURE_MENU_VISIBLE 3u
#define SCOPE_MEASURE_MENU_COUNT 4u
#define SCREENSHOT_OVERLAY_MS 1400u

enum {
    SCREENSHOT_STATE_SAVING,
    SCREENSHOT_STATE_OK,
    SCREENSHOT_STATE_ERROR,
    SCREENSHOT_STATE_RECORDING,
};

typedef enum {
    UI_MODE_DMM,
    UI_MODE_SCOPE,
    UI_MODE_GEN,
    UI_MODE_COUNT,
} ui_mode_t;

typedef enum {
    UI_OVERLAY_NONE,
    UI_OVERLAY_MODE_MENU,
    UI_OVERLAY_SETTINGS,
} ui_overlay_t;

typedef enum {
    MENU_ITEM_PLOT = 0,
    MENU_ITEM_FFT_WINDOW,
    MENU_ITEM_FFT_DISPLAY,
    MENU_ITEM_MATH_MODE,
    MENU_ITEM_MATH_OP,
    MENU_ITEM_HIDE_TRACES,

    MENU_ITEM_BODE_START,
    MENU_ITEM_BODE_STOP,
    MENU_ITEM_BODE_STEPS,
    MENU_ITEM_BODE_SWEEP
} math_menu_item_t;


typedef struct {
    ui_mode_t mode;
    ui_overlay_t overlay;
    uint8_t running;
    uint8_t auto_range;
    uint8_t chrome_visible;
    uint8_t active_ch;
    uint8_t dmm_mode;
    uint8_t scope_timebase;
    uint8_t scope_vdiv;
    uint8_t scope_display;
    uint8_t scope_cursor_mode;
    uint8_t scope_cursor_sel;
    uint8_t scope_param;
    uint8_t scope_channel_menu;
    uint8_t scope_trigger_menu;
    uint8_t scope_measure_menu;
    uint8_t scope_measure_menu_sel;
    uint8_t scope_cursor_menu;
    uint8_t scope_cursor_menu_sel;
    uint8_t scope_move_mode;
    uint8_t scope_move_sel;
    uint8_t scope_trigger_source;
    uint8_t scope_trigger_mode;
    uint8_t scope_trigger_edge;
    uint8_t scope_trigger_level;
    uint8_t scope_afterglow;
    uint8_t gen_wave;
    uint8_t gen_param;
    uint8_t gen_duty_percent;
    uint8_t gen_amp_tenths_v;
    uint32_t gen_freq_hz;
    uint32_t sleep_ms;
    uint16_t idle_ms;
    uint16_t battery_ms;
    uint16_t charger_ms;
    uint16_t battery_blink_ms;
    uint16_t softkeys_ms;
    uint16_t scope_move_menu_ms;
    uint16_t scope_ms;
    uint16_t dmm_render_ms;
    uint16_t screenshot_overlay_ms;
    uint16_t boot_export_overlay_ms;
    uint16_t scope_phase;
    uint8_t battery_blink_on;
    uint8_t battery_low;          // low-battery warning shown
    uint8_t battery_low_count;    // consecutive low readings
    uint8_t menu_index;
    uint8_t settings_row;
    uint8_t sleep_due;
    uint8_t dmm_render_pending;
    uint8_t screenshot_state;
    uint8_t screenshot_title;     // overlay title: 0 screenshot, 1 data log
    uint8_t boot_export_state;
    uint8_t boot_export_result;
    uint8_t boot_export_percent;
} ui_state_t;

typedef struct {
    uint8_t valid;
    uint8_t pct;
    uint8_t charging;
    uint8_t full;
    uint16_t voltage_bucket;
} battery_snapshot_t;


enum {
    SCOPE_TRACE_STEP = 3,
    SCOPE_TRACE_MAX_POINTS = 101,
    SCOPE_SAMPLE_COUNT = 2048,
    SCOPE_SAMPLE_BYTES = SCOPE_SAMPLE_COUNT * 2,
    SCOPE_SAMPLES_PER_DIV = 25,
    SCOPE_VISIBLE_SAMPLE_COUNT = SCOPE_X_DIVS * SCOPE_SAMPLES_PER_DIV,
    SCOPE_FAST_HW_SAMPLE_NS = 20,
#if HW_TARGET_HW40
    SCOPE_FAST_HW_TIMEBASE_MAX = 5,
    SCOPE_SOFT_ROLL_TIMEBASE = 255,
    SCOPE_IRQ_ROLL_TIMEBASE_START = 21,
    SCOPE_SLOW_ROLL_TIMEBASE_START = 21,
#else
    SCOPE_FAST_HW_TIMEBASE_MAX = 3,
    SCOPE_SOFT_ROLL_TIMEBASE = 18,
    SCOPE_IRQ_ROLL_TIMEBASE_START = 19,
    SCOPE_SLOW_ROLL_TIMEBASE_START = SCOPE_SOFT_ROLL_TIMEBASE,
#endif
    SCOPE_SLOW_ROLL_MAX_POINTS = 300,
    SCOPE_SLOW_ROLL_MIN_MS = 20,
    SCOPE_SOFT_ROLL_MAX_POINTS_PER_FRAME = 12,
    SCOPE_MEASURE_WINDOW = 10,
    SCOPE_FREQ_AVG_START = 3,
    SCOPE_FREQ_AVG_COUNT = 4,
};

typedef struct {
    uint8_t valid;
    uint8_t ch2;
    uint8_t timebase;
    uint8_t count;
    uint16_t phase;
    uint16_t frame_id;
    uint16_t width;
    int16_t x0;
    int16_t center;
    int16_t amp;
    int16_t min_y;
    int16_t max_y;
    int16_t y[SCOPE_TRACE_MAX_POINTS];
} scope_trace_cache_t;
enum {
    BODE_MAX_STEPS = SETTINGS_BODE_MAX_STEPS,
    BODE_DWELL_FRAMES = 4u,
    BODE_RETRY_FRAMES = 24u,          // frames without a usable signal before a step is skipped
};

enum {
    BODE_MEASURE_NO_SIGNAL,
    BODE_MEASURE_OK,
    BODE_MEASURE_CHANNELS_OFF,
};
#define BODE_GAIN_FLOOR_DB (-60.0f)   // plotted for a step with no measurable signal
#define BODE_MIN_REF_MAG 1.0f         // raw FFT bin magnitude (mV x N/4)
typedef struct {
    uint8_t valid;
    uint8_t scope_timebase;
    uint8_t trigger_source;
    uint8_t trigger_mode;
    uint8_t ch_enabled[2];
    uint8_t hide_traces;
} bode_saved_state_t;

enum {
    Y_HEADER = 0,
    H_HEADER = 27,
    Y_BODY = 27,
    H_BODY = 174,
    Y_SOFT = 201,
    H_SOFT = 39,
    CHROME_IDLE_MS = 2200,
    SOFTKEY_FLASH_MS = 1400,
    SCOPE_CHANNEL_MENU_MS = 5000,
    SCOPE_MOVE_MENU_MS = SCOPE_CHANNEL_MENU_MS,
    CHARGER_POLL_MS = 1000,
    BATTERY_MEASURE_MS = 10000,
    BATTERY_LOW_BLINK_MS = 2000,
    BATTERY_LOW_PCT = 10,
    BATTERY_LOW_CLEAR_PCT = 15,
    BATTERY_LOW_CONFIRM = 3,
    SCOPE_FRAME_MS = 60,
    DMM_FAST_RENDER_MS = 80,
    DMM_STATS_ZERO_RESET_SAMPLES = 8,
    SETTINGS_ROW_COUNT = 7,
    SETTINGS_SELECTABLE_COUNT = 6,
    SETTINGS_LANGUAGE_ROW = 4,
    SETTINGS_BOOT_EXPORT_ROW = 5,
    GEN_PREVIEW_CYCLES = 3,
    GEN_DEFERRED_APPLY_MS = 100,
};

enum {
    SCOPE_DISPLAY_YT,
    SCOPE_DISPLAY_ROLL,
    SCOPE_DISPLAY_XY,
    SCOPE_DISPLAY_COUNT,
};

enum {
    SCOPE_CURSOR_OFF,
    SCOPE_CURSOR_TIME,
    SCOPE_CURSOR_LEVEL,
    SCOPE_CURSOR_BODE,
    SCOPE_CURSOR_COUNT,
};

// Legacy palette names, now the engineering-panel theme colours (theme.h).
static const uint16_t C_BG = TH_BG;
static const uint16_t C_TOP = TH_BG_DEEP;
static const uint16_t C_PANEL_2 = TH_PANEL;
static const uint16_t C_GRID = TH_LINE;
static const uint16_t C_TEXT = TH_TEXT;
static const uint16_t C_MUTED = TH_MUTED;
static const uint16_t C_WARN = TH_RED;
static const uint16_t C_CH1 = RGB565(245, 197, 66);
static const uint16_t C_CH2 = TH_CYAN;
static const uint16_t C_DMM = TH_GREEN;
static const uint16_t C_SCOPE = TH_ACCENT_SCOPE;
static const uint16_t C_GEN = TH_VIOLET;
// Oscilloscope graticule background.
#define SCOPE_GRID_BG TH_BG_DEEP
static const uint16_t C_BATT = RGB565(232, 240, 246);
static const uint16_t C_BATT_FULL = RGB565(232, 240, 246);

enum {
    GEN_PARAM_WAVE,
    GEN_PARAM_FREQ,
    GEN_PARAM_DUTY,
    GEN_PARAM_AMP,
    GEN_PARAM_COUNT,
};

enum {
    SCOPE_PARAM_VIEW,
    SCOPE_PARAM_ENABLE,
    SCOPE_PARAM_PROBE,
    SCOPE_PARAM_GAIN,
    SCOPE_PARAM_COUPLING,
    SCOPE_PARAM_ZERO,
    SCOPE_PARAM_POSITION,
    SCOPE_PARAM_TIME,
    SCOPE_PARAM_TRIGGER,
    SCOPE_PARAM_CURSOR,
    SCOPE_PARAM_TRIG_SOURCE,
    SCOPE_PARAM_TRIG_LEVEL,
    SCOPE_PARAM_TRIG_TYPE,
    SCOPE_PARAM_TRIG_EDGE,
    SCOPE_PARAM_MEASURE,
    SCOPE_PARAM_COUNT,
};

enum {
    SCOPE_TRIGGER_AUTO,
    SCOPE_TRIGGER_NORMAL,
    SCOPE_TRIGGER_SINGLE,
    SCOPE_TRIGGER_COUNT,
};

enum {
    SCOPE_MEASURE_VPP,
    SCOPE_MEASURE_VMAX,
    SCOPE_MEASURE_VMIN,
    SCOPE_MEASURE_VAVG,
    SCOPE_MEASURE_VRMS,
    SCOPE_MEASURE_FREQ,
    SCOPE_MEASURE_COUNT,
};
static const uint32_t scope_timebase_unit_ns[] = {
    5u, 10u, 20u, 50u, 100u, 200u, 500u,
    1000u, 2000u, 5000u, 10000u, 20000u, 50000u,
    100000u, 200000u, 500000u, 1000000u, 2000000u, 5000000u,
    10000000u, 20000000u, 50000000u, 100000000u, 200000000u,
    500000000u, 1000000000u,
};
enum {
    SCOPE_TIMEBASE_COUNT = sizeof(scope_timebase_unit_ns) / sizeof(scope_timebase_unit_ns[0]),
};
static const char *const scope_timebases[] = {
    "50NS", "100NS", "200NS", "500NS", "1US", "2US", "5US",
    "10US", "20US", "50US", "100US", "200US", "500US",
    "1MS", "2MS", "5MS", "10MS", "20MS", "50MS",
    "100MS", "200MS", "500MS", "1S", "2S", "5S", "10S",
};
static const char *const scope_timebases_short[] = {
    "50N", "100N", "200N", "500N", "1U", "2U", "5U",
    "10U", "20U", "50U", "100U", "200U", "500U",
    "1M", "2M", "5M", "10M", "20M", "50M",
    "100M", "200M", "500M", "1S", "2S", "5S", "10S",
};
static const char *const scope_vdivs_short[] = {
    "20MV", "50MV", "100MV", "200MV", "500MV", "1V", "2V", "5V", "10V",
};
static const char *const scope_vdivs_x10_short[] = {
    "200MV", "500MV", "1V", "2V", "5V", "10V", "20V", "50V", "100V",
};
static const uint32_t scope_vdiv_base_mv[] = {20u, 50u, 100u, 200u, 500u, 1000u, 2000u, 5000u, 10000u};
enum {
    SCOPE_VDIV_COUNT = sizeof(scope_vdiv_base_mv) / sizeof(scope_vdiv_base_mv[0]),
};
static const char *const scope_cursor_short[] = {"OFF", "T", "Y", "B"};
static const char *const scope_trigger_short[] = {"AUTO", "NORM", "SNGL"};
static const uint8_t scope_global_param_order[] = {
    SCOPE_PARAM_POSITION,
    SCOPE_PARAM_CURSOR,
    SCOPE_PARAM_TRIGGER,
    SCOPE_PARAM_MEASURE,
};
static const uint8_t scope_channel_param_order[] = {
    SCOPE_PARAM_ENABLE,
    SCOPE_PARAM_PROBE,
    SCOPE_PARAM_COUPLING,
    SCOPE_PARAM_GAIN,
};
static const uint8_t scope_trigger_param_order[] = {
    SCOPE_PARAM_TRIG_SOURCE,
    SCOPE_PARAM_TRIG_EDGE,
    SCOPE_PARAM_TRIG_TYPE,
    SCOPE_PARAM_TRIG_LEVEL,
};
static const uint8_t beep_level_percent[SETTINGS_LEVEL_COUNT] = {0, 10, 50, 75, 100};
static const uint8_t brightness_level_percent[SETTINGS_LEVEL_COUNT] = {20, 40, 60, 80, 100};

static const int8_t scope_sine_lut[64] = {
    0, 6, 13, 19, 25, 31, 36, 41,
    45, 49, 53, 56, 59, 61, 63, 64,
    64, 64, 63, 61, 59, 56, 53, 49,
    45, 41, 36, 31, 25, 19, 13, 6,
    0, -6, -13, -19, -25, -31, -36, -41,
    -45, -49, -53, -56, -59, -61, -63, -64,
    -64, -64, -63, -61, -59, -56, -53, -49,
    -45, -41, -36, -31, -25, -19, -13, -6,
};

enum {
    BOOT_EXPORT_UI_NONE,
    BOOT_EXPORT_UI_CONFIRM,
    BOOT_EXPORT_UI_SAVING,
    BOOT_EXPORT_UI_RESULT,
};

typedef enum {
    UI_RENDER_FULL,
    UI_RENDER_MODE_CONTENT,
    UI_RENDER_LOCAL_CHANGE,
    UI_RENDER_DMM_READING,
    UI_RENDER_BATTERY,
    UI_RENDER_SCOPE_FRAME,
    UI_RENDER_GEN_PARAMS,
    UI_RENDER_GEN_PREVIEW_PARAMS,
} ui_render_job_t;

// ---------------------------------------------------------------------------
// Waveform CSV export (WAV_nn.CSV next to the IMG_nn.BMP screenshot).
// Every data row has the same width, so any byte range of the file can be
// rendered on demand without buffering 2048 rows in RAM.
//   "iiii,uuuuuuuuu.fff,vvvvvvvv,vvvvvvvv\r\n"  (index, time in us, CH1 mV, CH2 mV)
// ---------------------------------------------------------------------------
enum {
    CSV_ROW_LEN = 38,
    CSV_HEADER_MAX = 192,
};

// ---- ui.c ----
extern ui_state_t ui;
extern uint8_t ui_load_pct;
extern uint8_t ui_load_peak_pct;
extern uint16_t ui_render_ms_x10;
extern uint8_t beep_preview_requested;
extern uint16_t ui_meter_seq;   // multimeter readings received (MEAS:STREAM)
extern uint8_t ui_edit_digit_index;
extern uint8_t ui_edit_digit_active;
extern settings_state_t ui_settings;
void ui_draw_mode_content_scene(void);
void ui_render(void);
void ui_render_mode_content(void);
void ui_render_local_change(void);
void ui_redraw_battery_status(void);
void ui_render_scope_frame(void);
void ui_render_gen_params(void);
void ui_switch_mode(ui_mode_t mode);
void cycle_u8(uint8_t *value, uint8_t count, int8_t dir);
void ui_render_gen_adjust_result(uint8_t render);

// ---- ui_persist.c ----
void ui_settings_copy(settings_state_t *dst, const settings_state_t *src);
void ui_apply_saved_runtime_settings(void);
uint32_t settings_sleep_timeout_ms(void);

// ---- ui_dmm.c ----
extern meter_stats_t dmm_stats;
extern meter_range_t dmm_range;
extern uint8_t dmm_hold_active;
extern uint8_t dmm_rel_active;
extern uint8_t dmm_live_wire_alert;
uint8_t dmm_group_first(uint8_t mode);
uint8_t dmm_group_count(uint8_t first);
uint8_t dmm_sanitize_mode(uint8_t mode);
void dmm_stats_reset(void);
void dmm_range_unlock(void);
void dmm_stats_update(void);
__attribute__((noinline)) const char *dmm_display_value(void);
__attribute__((noinline)) const char *dmm_display_unit(void);
__attribute__((noinline)) uint8_t dmm_voltage_warning_level(void);
void dmm_toggle_range_lock(void);
void dmm_build_view(scr_dmm_view_t *v);
void dmm_pause_for_menu_overlay(void);
void dmm_apply_selected_mode(void);
void dmm_toggle_hold(void);
void dmm_toggle_relative(void);
void dmm_step_group(uint8_t first, uint8_t count, int8_t dir);
void dmm_step_all_modes(int8_t dir);
// Data logger (dmm_log.c): CH1 long on the multimeter screen, remote LOG:*.
uint8_t dmm_log_active(void);
uint8_t dmm_log_begin(uint16_t interval_s);
uint8_t dmm_log_end(void);             // stops and saves; 0 if the save failed
void dmm_log_service(uint32_t elapsed_ms);
void dmm_log_toggle(void);
// Multimeter extras (ui_dmm.c over dmm_tools.c).
extern uint8_t dmm_tol_step;
void dmm_tools_update(void);
void dmm_tools_build_view(scr_dmm_view_t *v);
uint8_t dmm_tol_adjust(int8_t dir);
void dmm_tol_set_step(uint8_t step);
uint8_t dmm_sort_now(void);                        // dmm_sort_t
uint8_t dmm_eseries_text(char e24[8], char e96[8]);
uint16_t dmm_breaks(uint8_t *armed);
void dmm_log_status(uint8_t *active, uint16_t *interval_s, uint32_t *samples, uint16_t *files);

// ---- ui_gen.c ----
extern uint8_t gen_freq_edit_pos;
extern uint8_t gen_freq_unit;
extern uint8_t gen_deferred_apply;
extern uint16_t gen_deferred_apply_ms;
extern uint8_t gen_output_applied;
extern uint8_t gen_running;
extern uint8_t gen_sweep_menu_active;
extern uint8_t gen_sweep_row_selected;
extern uint8_t gen_sweep_mode;
extern uint32_t siggen_sweep_start_hz;
extern uint32_t siggen_sweep_stop_hz;
extern uint16_t gen_sweep_ms;
extern uint8_t gen_fm_mode;
extern uint8_t gen_fm_source;
extern uint32_t gen_fm_freq_hz;
extern uint32_t gen_sweep_elapsed_ms;
extern uint8_t sweep_start_unit;
extern uint8_t sweep_stop_unit;
extern uint8_t fm_freq_unit;
extern uint16_t gen_fm_phase;
extern uint8_t arb_file_index;
uint32_t freq_clamp_display(uint32_t hz, uint8_t unit);
uint8_t freq_unit_fit(uint32_t hz);
uint8_t digit_index_step(uint8_t index, uint8_t max_index, int8_t step);
uint32_t digit_edit(uint32_t value, uint8_t index, int8_t delta);
void freq_field_edit(uint32_t *hz, uint8_t *unit, uint8_t index, int8_t delta);
uint16_t gen_freq_editor_value(void);
void gen_freq_sync_editor_unit(void);
uint32_t log_interpolate_u32(uint32_t start, uint32_t stop, float progress);
void gen_cycle_wave(int8_t dir);
void gen_normalize_param(void);
void gen_build_view(scr_gen_view_t *v);
void gen_step_param(int8_t dir);
void gen_select_param(uint8_t param);
void gen_advance_editor_or_param(int8_t dir);
void gen_select_or_advance_param(uint8_t param);
void gen_prepare_state(void);
uint32_t gen_get_current_sweep_freq(void);
void gen_apply(void);
void gen_stop(void);
void arb_load_waveform(void);
uint8_t gen_adjust_current_value(int8_t dir, uint8_t repeat);
uint8_t ui_handle_keys_gen_sweep_menu(uint32_t events);
void gen_sweep_menu_close(void);

// ---- ui_scope.c ----
extern uint16_t scope_frame_age_ms;
extern uint16_t scope_frame_measured_ms;
extern uint8_t scope_samples[SCOPE_SAMPLE_BYTES] __attribute__((aligned(4)));
extern uint8_t scope_frame_valid;
extern uint16_t scope_frame_id;
extern uint8_t scope_min_raw[2];
extern uint8_t scope_max_raw[2];
extern uint8_t scope_avg_raw[2];
extern uint8_t scope_ch_enabled[2];
extern uint8_t scope_probe_x10[2];
extern uint8_t scope_vdiv_ch[2];
extern uint8_t scope_coupling_dc[2];
extern int16_t scope_zero_offset[2];
extern uint8_t scope_auto_zero_active;
extern uint8_t scope_auto_zero_mask;
extern uint8_t scope_auto_zero_stable_count;
extern uint8_t scope_auto_zero_steps_left;
extern uint8_t scope_auto_time_active;
extern uint8_t scope_auto_time_mask;
extern uint8_t scope_auto_time_steps_left;
extern uint8_t scope_auto_channel_mask;
extern uint8_t scope_auto_channel_steps_left;
extern uint8_t scope_auto_channel_second_pass;
extern uint8_t scope_cursor_x[2];
extern uint8_t scope_cursor_y[2];
extern int16_t scope_cursor_time_value[2];
extern uint8_t scope_cursor_timebase[2];
extern int32_t scope_cursor_level_mv[2];
extern int8_t scope_ch_pos[2];
extern int8_t scope_h_pos;
extern int8_t scope_h_value_pos;
extern uint8_t scope_h_value_timebase;
extern uint8_t scope_measure_param;
extern uint8_t scope_measure_mask[2];
extern uint8_t scope_measure_visible;
extern uint16_t scope_roll_offset;
extern uint16_t scope_slow_roll_count;
extern uint16_t scope_trigger_offset;
extern uint8_t scope_trigger_locked;
extern int16_t scope_roll_display_offset;
extern int16_t scope_after_y[2][SCOPE_TRACE_MAX_POINTS];
extern uint8_t scope_after_count[2];
extern uint8_t scope_after_valid[2];
extern uint8_t scope_hide_traces;
uint8_t scope_safe_display(void);
uint8_t scope_safe_cursor(void);
uint8_t scope_safe_timebase(void);
uint8_t scope_slow_roll_active(void);
uint8_t scope_slow_roll_raw_at(uint8_t ch, uint16_t logical_index);
void scope_roll_trigger_reset(void);
uint8_t scope_safe_vdiv(void);
uint8_t scope_channel_range_index(uint8_t idx);
uint16_t scope_bias_dac_for_channel(uint8_t idx);
uint8_t scope_param_is_channel(uint8_t param);
uint8_t scope_param_is_trigger(uint8_t param);
uint8_t scope_measure_bit(uint8_t measure);
uint8_t scope_measure_valid_mask(void);
uint8_t scope_measure_enabled_for(uint8_t idx, uint8_t measure);
uint8_t scope_trigger_source_index(void);
void scope_sanitize_state(void);
const char *scope_param_value(uint8_t param);
uint16_t scope_menu_accent(void);
uint16_t scope_visible_sample_count(void);
uint16_t scope_capture_window_start(void);
uint8_t scope_append_text(char *out, uint8_t pos, uint8_t max_len, const char *text);
uint16_t scope_visible_grid_height(void);
int16_t scope_visible_grid_mid_y(void);
int16_t scope_channel_base_center_for(uint8_t idx);
int8_t scope_clamp_channel_pos(uint8_t idx, int16_t pos);
int32_t scope_signed_round_div(int32_t value, int32_t divisor);
void scope_cursor_time_sync_screen(void);
void scope_cursor_store_time_from_raw(uint8_t idx);
void scope_cursor_level_sync_screen(void);
void scope_cursor_store_level_from_raw(uint8_t idx);
int16_t scope_sine_interp(uint16_t phase);
uint16_t scope_frame_interval_ms(void);
uint8_t scope_poll_frame(void);
void scope_apply_settings_keep_frame(uint8_t keep_frame);
void scope_apply_settings(void);
uint8_t scope_display_sample_raw(uint16_t x, uint8_t ch, uint16_t width);
int16_t scope_sample_y(uint16_t x,
                              uint8_t ch2,
                              int16_t center,
                              int16_t amp,
                              uint16_t width,
                              int16_t min_y,
                              int16_t max_y);
uint8_t scope_sample_raw_at(uint16_t idx, uint8_t ch2);
uint16_t scope_dim_color(uint16_t color);
uint32_t scope_timebase_unit_ns_value(void);
uint32_t scope_sample_period_ns(void);
uint32_t scope_vdiv_mv_for_channel(uint8_t idx);
uint32_t scope_vdiv_mv(void);
int32_t scope_raw_delta_mv(uint8_t idx, uint8_t raw);
void scope_measure_value_for(char out[12], uint8_t idx, uint8_t measure);
uint8_t scope_measure_enabled_count(uint8_t ch);
uint16_t scope_channel_color(uint8_t ch);
uint16_t scope_channel_header_color(uint8_t ch);
int16_t scope_channel_center(int16_t base, uint8_t ch2);
uint8_t scope_h_value_outside_visible(void);
int16_t scope_raw_to_y(uint8_t ch, uint8_t raw, int16_t center, int16_t amp, uint16_t gy, uint16_t gh);
uint8_t scope_any_menu_open(void);
uint8_t scope_softkey_menu_open(void);
void scope_clear_menus(void);
uint8_t scope_close_open_menu(void);

// ---- ui_scope_ctl.c ----
void scope_step_cursor_menu(int8_t dir);
void scope_step_measure_menu(int8_t dir);
void scope_select_measure_menu_item(uint8_t item);
void scope_adjust_measure_menu_item(int8_t dir);
void scope_select_cursor_menu_item(uint8_t item);
void scope_step_param(int8_t dir);
int8_t scope_h_pos_from_value(void);
void scope_step_timebase(int8_t dir);
void scope_adjust_cursor_menu_value(int8_t dir, uint8_t repeat);
void scope_adjust_active_channel_pos(int8_t dir);
void scope_adjust_h_pos(int8_t dir);
void scope_transient_menu_touch(void);
void scope_select_or_reset_move_zero(void);
void scope_move_key_in_menu(void);
void scope_open_move_mode(void);
void scope_close_cursor_menu(void);
void scope_open_cursor_menu(void);
void scope_cycle_active_channel_vdiv(int8_t dir);
void scope_adjust_trigger_level_key(int8_t dir, uint8_t repeat);
void scope_open_measure_menu(void);
void scope_close_measure_menu(void);
void scope_open_trigger_menu(uint8_t param);
void scope_close_trigger_menu(void);
uint8_t scope_auto_zero_long_mask(void);
void scope_auto_zero_begin(uint8_t mask);
void scope_auto_zero_service(void);
uint8_t scope_channel_mid_raw(uint8_t idx);
uint8_t scope_auto_time_service(void);
void scope_auto_setup_request(uint8_t mask);
void scope_auto_channel_request(uint8_t mask);
void scope_auto_channel_service(void);
void scope_adjust_selected_param(int8_t dir);
void scope_select_or_advance_param(uint8_t param);
uint8_t scope_play_menu_value(void);
void scope_channel_key(uint8_t channel);

// ---- ui_scope_draw.c ----
const char *scope_cursor_chip_label(void);
const char *scope_timebase_chip_label(void);
const char *scope_vdiv_chip_label(void);
const char *scope_channel_enable_label(void);
const char *scope_probe_label(void);
const char *scope_coupling_label(void);
const char *scope_zero_label(void);
const char *scope_position_label(void);
const char *scope_trigger_chip_label(void);
const char *scope_trigger_source_label(void);
const char *scope_trigger_level_label(void);
const char *scope_trigger_edge_label(void);
const char *scope_measure_chip_label(void);
void draw_scope_param_row(void);
void draw_scope_channel_param_row(void);
void draw_scope_trigger_param_row(void);
void draw_scope_measure_param_row(void);
void draw_scope_cursor_param_row(void);
void draw_scope_move_param_row(void);
void scope_label(uint16_t x, uint16_t y, const char *text, uint16_t color);
uint16_t scope_label_width(const char *text);
void scope_trace_invalidate(void);
void scope_format_measure_voltage(char out[12], int32_t mv);
void draw_scope_calibration_overlay(void);
void scope_format_frequency_reading(char out[12], uint32_t hz);
void draw_scope_immersive(void);
void draw_scope_header(void);
void ui_draw_scope_frame_scene(void);

// ---- ui_math.c ----
extern uint8_t ui_math_menu_visible;
extern uint8_t scope_math_selected;
extern uint8_t scope_math_mode;
extern uint8_t scope_math_op;
extern uint8_t scope_fft_src;
extern uint8_t scope_fft_window;
extern uint8_t scope_fft_display;
extern uint32_t bode_start_hz;
extern uint32_t bode_stop_hz;
extern uint8_t bode_steps;
extern uint8_t bode_start_unit;
extern uint8_t bode_stop_unit;
extern uint8_t bode_cursor_sub;
extern uint8_t bode_siggen_active;
extern uint8_t scope_fft_src_menu_saved;
uint8_t bode_clamp_steps(uint32_t steps);
void ui_draw_math_menu(void);
void ui_draw_fft_spectrum(uint16_t gx, uint16_t gy, uint16_t gw, uint16_t gh);
float fast_ln(float x);
float fast_exp(float x);
uint32_t bode_step_freq_for(uint8_t step, uint8_t total_steps);
void bode_shutdown(uint8_t restore_scope_hw);
void bode_begin_sweep(void);
uint8_t bode_sweep_service(void);
// Measured points of the last sweep (also after it was stopped early).
uint8_t bode_result_count(void);
uint8_t bode_result_running(void);
uint32_t bode_result_freq_hz(uint8_t step);
float bode_result_gain_db(uint8_t step);
float bode_result_phase_deg(uint8_t step);
void ui_draw_bode(uint16_t gx, uint16_t gy, uint16_t gw, uint16_t gh);
void ui_draw_math_waveform(uint16_t gx, uint16_t gy, uint16_t gw, uint16_t gh);
uint8_t ui_handle_keys_math_menu(uint32_t events);
void math_menu_close(void);

// ---- ui_views.c ----
void format_u8_2(uint8_t value, char out[3]);
void format_u16_3(uint16_t value, char out[4]);
void format_gen_freq_digits(char out[5]);
void battery_snapshot_store(void);
uint8_t battery_snapshot_changed(void);
scr_status_t ui_build_status(void);
void draw_dmm_panel(void);
void draw_dmm_softkeys(void);
void draw_dmm_screen(void);
void format_4_digits(uint32_t value, char out[5]);
void draw_gen_param_row(uint16_t x, uint16_t y);
void draw_generator(void);
void draw_gen_preview_and_params(void);
void draw_mode_menu(void);
void draw_settings_menu(void);
void draw_boot_export_overlay(void);
void draw_fw_update_overlay(uint16_t bg);
void draw_screenshot_overlay(uint16_t bg);
void draw_softkeys(void);
uint8_t battery_blink_tick(uint32_t elapsed_ms);
void battery_low_update(void);
void softkeys_flash_for(uint16_t ms);
void softkeys_flash(void);

// ---- ui_export.c ----
uint8_t scope_csv_prepare(void);
uint32_t scope_csv_size(void);
uint8_t scope_csv_render(uint32_t offset, uint8_t *dst, uint16_t len);
// Bode results as CSV (BOD_nn.CSV / remote BODE?); 0 when nothing was measured.
uint8_t bode_csv_prepare(void);
uint32_t bode_csv_size(void);
uint8_t bode_csv_render(uint32_t offset, uint8_t *dst, uint16_t len);
void capture_screenshot_now(void);

// ---- per-screen key handlers (strategy table in ui_keys.c) ----
void dmm_on_softkey(uint8_t index);
void dmm_on_ok(void);
void dmm_on_auto(void);
void dmm_on_save(void);
void dmm_on_channel(uint8_t ch);
void dmm_on_adjust(int8_t dir, uint8_t repeat);
void gen_on_softkey(uint8_t index);
void gen_on_ok(void);
void gen_on_auto(void);
void gen_on_save(void);
void gen_on_channel(uint8_t ch);
void gen_on_adjust(int8_t dir, uint8_t repeat);
void scope_on_softkey(uint8_t index);
void scope_on_ok(void);
void scope_on_auto(void);
void scope_on_save(void);
void scope_on_channel(uint8_t ch);
void scope_on_adjust(int8_t dir, uint8_t repeat);

// ---- MATH menu source (scope_fft_src) ----
typedef enum {
    SCOPE_FFT_OFF,
    SCOPE_FFT_CH1,      // spectrum of CH1
    SCOPE_FFT_CH2,      // spectrum of CH2
    SCOPE_FFT_XY,       // XY display
    SCOPE_FFT_BODE,     // Bode sweep
} scope_fft_src_t;

static inline uint8_t scope_fft_is_spectrum(void) {
    return (uint8_t)(scope_fft_src == SCOPE_FFT_CH1 || scope_fft_src == SCOPE_FFT_CH2);
}

// ---- generator SWEEP / FM menu rows (gen_sweep_row_selected) ----
typedef enum {
    SWEEP_ROW_MODE,         // off / linear / log
    SWEEP_ROW_TIME,         // sweep duration, ms
    SWEEP_ROW_START,
    SWEEP_ROW_STOP,
    SWEEP_ROW_FM,           // FM on / off
    SWEEP_ROW_FM_SOURCE,    // sine / triangle / square
    SWEEP_ROW_FM_FREQ,
    SWEEP_ROW_COUNT,
} sweep_row_t;
