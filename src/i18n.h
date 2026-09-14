#pragma once

#include <stdint.h>

// User-visible strings of the non-oscilloscope screens. Every id has one
// entry per language in i18n.c; `tr()` returns the active language's text
// (UTF-8). Keep the order here and in the tables in sync.
typedef enum {
    // modes / titles
    STR_MULTIMETER,
    STR_OSCILLOSCOPE,
    STR_SIGNAL_GENERATOR,
    STR_SETTINGS,
    STR_MENU,
    STR_TAB_DMM,
    STR_TAB_SCOPE,
    STR_TAB_GEN,

    // multimeter modes (long)
    STR_DMM_AUTO,
    STR_DMM_DCV,
    STR_DMM_ACV,
    STR_DMM_RES,
    STR_DMM_DIODE,
    STR_DMM_CAP,
    STR_DMM_LIVE,
    STR_DMM_CONT,
    STR_DMM_TEMP,
    STR_DMM_AC_HI,
    STR_DMM_DC_HI,
    STR_DMM_AC_LO,
    STR_DMM_DC_LO,
    // multimeter modes (short, for chips)
    STR_DMM_S_AUTO,
    STR_DMM_S_DCV,
    STR_DMM_S_ACV,
    STR_DMM_S_RES,
    STR_DMM_S_DIODE,
    STR_DMM_S_CAP,
    STR_DMM_S_LIVE,
    STR_DMM_S_CONT,
    STR_DMM_S_TEMP,
    STR_DMM_S_AC_HI,
    STR_DMM_S_DC_HI,
    STR_DMM_S_AC_LO,
    STR_DMM_S_DC_LO,
    // multimeter chips / status
    STR_DMM_CHIP_VOHM,
    STR_DMM_CHIP_TEST,
    STR_DMM_CHIP_SENSE,
    STR_DMM_CHIP_CURRENT,
    STR_DMM_GROUP_VOHM,
    STR_DMM_GROUP_TEST,
    STR_DMM_GROUP_SENSE,
    STR_DMM_GROUP_CURRENT_1,
    STR_DMM_GROUP_CURRENT_2,
    STR_HOLD,
    STR_REL,
    STR_AUTO_RANGE,
    STR_MANUAL_RANGE,
    STR_ALERT_LIVE_WIRE,
    STR_ALERT_DANGER_V,
    STR_ALERT_HIGH_V,
    STR_ALERT_USE_HI_JACK,
    STR_ALERT_USE_LO_JACK,
    STR_STAT_MIN,
    STR_STAT_AVG,
    STR_STAT_MAX,
    STR_REF,
    STR_OPEN,
    STR_LIVE,

    // generator
    STR_GEN_WAVE,
    STR_GEN_FREQ,
    STR_GEN_DUTY,
    STR_GEN_AMP,
    STR_GEN_OUTPUT,
    STR_ON,
    STR_OFF,
    STR_GEN_NO_FILE,
    STR_GEN_POINTS,
    STR_GEN_SWEEP_TITLE,
    STR_GEN_SWEEP_MODE,
    STR_GEN_SWEEP_TIME,
    STR_GEN_START_FREQ,
    STR_GEN_STOP_FREQ,
    STR_GEN_FM_MODE,
    STR_GEN_FM_WAVE,
    STR_GEN_FM_FREQ,
    STR_GEN_LINEAR,
    STR_GEN_LOG,
    STR_GEN_SINE,
    STR_GEN_TRIANGLE,
    STR_GEN_SQUARE,
    STR_GEN_HINT_CLOSE,
    // waveform names (long)
    STR_WAVE_SINE,
    STR_WAVE_RECT,
    STR_WAVE_SAW,
    STR_WAVE_HALF,
    STR_WAVE_FULL,
    STR_WAVE_PSTEP,
    STR_WAVE_RSTEP,
    STR_WAVE_EXP_UP,
    STR_WAVE_EXP_DN,
    STR_WAVE_DC,
    STR_WAVE_MULTI,
    STR_WAVE_SINK,
    STR_WAVE_LORENTZ,
    STR_WAVE_TRIANGLE,
    STR_WAVE_NOISE,
    STR_WAVE_ARB,

    // settings
    STR_SET_BEEP,
    STR_SET_DISPLAY,
    STR_SET_START,
    STR_SET_SLEEP,
    STR_SET_LANGUAGE,
    STR_SET_INFO,
    STR_LEVEL_OFF,
    STR_LEVEL_LOW,
    STR_LEVEL_MEDIUM,
    STR_LEVEL_HIGH,
    STR_LEVEL_MAX,
    STR_BRIGHT_DIM,
    STR_BRIGHT_LOW,
    STR_BRIGHT_MEDIUM,
    STR_BRIGHT_HIGH,
    STR_BRIGHT_BRIGHT,
    STR_START_MENU,
    STR_START_DMM,
    STR_START_SCOPE,
    STR_START_GEN,
    STR_SLEEP_OFF,
    STR_SLEEP_10,
    STR_SLEEP_20,
    STR_SLEEP_30,
    STR_HINT_SETTINGS,

    // overlays
    STR_FW_UPDATE,
    STR_FW_RECEIVING,
    STR_FW_READY,
    STR_FW_FLASHING,
    STR_FW_NOT_FIRMWARE,
    STR_FW_TOO_LARGE,
    STR_FW_ERROR,
    STR_SCREENSHOT,
    STR_SS_SAVING,
    STR_SS_SAVED,
    STR_SS_ERROR,

    // status chips
    STR_CHIP_GEN,
    STR_CHIP_SWEEP,
    STR_CHIP_FM,

    STR_COUNT
} str_id_t;

typedef enum {
    LANG_EN,
    LANG_UK,
    LANG_COUNT
} lang_t;

const char *tr(str_id_t id);
void i18n_set_language(uint8_t lang);
uint8_t i18n_language(void);
const char *i18n_language_name(uint8_t lang);   // native name, e.g. "Українська"
