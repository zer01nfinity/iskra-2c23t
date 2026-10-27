#pragma once

#include <stdint.h>

// Generator waveforms: X(id, remote name). The order is the FPGA wave index.
#define SIGGEN_WAVE_LIST(X)        \
    X(SINE, "SINE")                \
    X(SQUARE, "SQUARE")            \
    X(SAW, "SAW")                  \
    X(HALF, "HALF")                \
    X(FULL, "FULL")                \
    X(POS_STEP, "STEPUP")          \
    X(REV_STEP, "STEPDN")          \
    X(EXP_RISE, "EXPUP")           \
    X(EXP_FALL, "EXPDN")           \
    X(DC, "DC")                    \
    X(MULTI_AUDIO, "MULTI")        \
    X(SINKER_PULSE, "SINK")        \
    X(LORENTZ, "LORENTZ")          \
    X(TRIANGLE, "TRI")             \
    X(NOISE, "NOISE")              \
    X(ARBITRARY, "ARB")

enum {
#define SIGGEN_WAVE_ENUM(id, name) SIGGEN_WAVE_##id,
    SIGGEN_WAVE_LIST(SIGGEN_WAVE_ENUM)
#undef SIGGEN_WAVE_ENUM
    SIGGEN_WAVE_COUNT,
};

void siggen_configure(uint8_t enabled, uint8_t wave, uint32_t freq_hz, uint8_t duty_percent, uint8_t amplitude_tenths_v);
void siggen_set_frequency(uint32_t freq_hz);
void siggen_set_arb_waveform(const uint8_t *samples, uint16_t count);
const uint8_t *siggen_get_arb_waveform(uint16_t *count);
void siggen_shutdown(void);
uint8_t siggen_ready(void);
