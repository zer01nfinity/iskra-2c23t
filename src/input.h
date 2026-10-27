#pragma once

// Key event logic: debouncing, a startup guard, short / long presses and
// accelerating auto-repeat. Pure (no hardware), host-tested in tests/input.c;
// board.c feeds it the raw key bitmap every main-loop pass.
//
// Events use the KEY_* bits from board.h:
//  - arrows: an event on press, then repeats (with KEY_REPEAT) while held:
//    first after 420 ms, every 160 ms, from 1.4 s every 80 ms, from 2.6 s every 40 ms
//  - F1..F4, AUTO, SAVE, CH1: the short event on release, or the *_LONG event
//    once after 700 ms (then no short event)
//  - other keys: an event on press

#include <stdint.h>

enum {
    INPUT_DEBOUNCE_POLLS = 2,       // equal samples needed before a change counts
    INPUT_STARTUP_GUARD_POLLS = 10, // keys held at power-on are ignored until released
    INPUT_LONG_PRESS_MS = 700,
    INPUT_REPEAT_START_MS = 420,
    INPUT_REPEAT_STAGE2_MS = 1400,
    INPUT_REPEAT_STAGE3_MS = 2600,
    INPUT_REPEAT_STAGE1_MS = 160,
    INPUT_REPEAT_STAGE2_INTERVAL_MS = 80,
    INPUT_REPEAT_STAGE3_INTERVAL_MS = 40,
    INPUT_LONG_KEY_COUNT = 7,
    INPUT_REPEAT_KEY_COUNT = 4,
};

typedef struct {
    uint16_t hold_ms;
    uint8_t long_sent;
} input_long_state_t;

typedef struct {
    uint16_t hold_ms;
    uint16_t repeat_ms;
} input_repeat_state_t;

typedef struct {
    uint8_t initialized;
    uint8_t guard_polls;
    uint8_t stable_count;
    uint32_t candidate;
    uint32_t stable;
    uint32_t last;
    uint32_t startup_block;
    input_long_state_t longs[INPUT_LONG_KEY_COUNT];
    input_repeat_state_t repeats[INPUT_REPEAT_KEY_COUNT];
} input_state_t;

// Zero-initialised state is valid. `raw` is the current key bitmap,
// `elapsed_ms` the time since the previous call.
uint32_t input_step(input_state_t *st, uint32_t raw, uint16_t elapsed_ms);
