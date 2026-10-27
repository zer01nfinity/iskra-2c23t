#include "input.h"

#include "board.h"

// Keys with a long action report their short action on release, so a long
// press never runs the short action first.
static const uint32_t long_keys[INPUT_LONG_KEY_COUNT][2] = {
    {KEY_MOVE, KEY_MOVE_LONG}, {KEY_F2, KEY_F2_LONG},     {KEY_F3, KEY_F3_LONG},   {KEY_F4, KEY_F4_LONG},
    {KEY_AUTO, KEY_AUTO_LONG}, {KEY_SAVE, KEY_SAVE_LONG}, {KEY_CH1, KEY_CH1_LONG},
};

static const uint32_t repeat_keys[INPUT_REPEAT_KEY_COUNT] = {KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN};

static uint32_t debounce(input_state_t *st, uint32_t raw) {
    if (raw == st->candidate) {
        if (st->stable_count < INPUT_DEBOUNCE_POLLS) {
            ++st->stable_count;
        }
    } else {
        st->candidate = raw;
        st->stable_count = 0;
    }
    if (st->stable_count >= INPUT_DEBOUNCE_POLLS) {
        st->stable = st->candidate;
    }
    return st->stable;
}

static uint16_t add_capped(uint16_t value, uint16_t add, uint16_t cap) {
    uint32_t sum = (uint32_t)value + add;
    return (uint16_t)(sum > cap ? cap : sum);
}

static uint32_t short_long_event(uint32_t now, uint32_t last, uint32_t key, uint32_t long_key,
                                 input_long_state_t *k, uint16_t elapsed_ms) {
    if (now & key) {
        if (!(last & key)) {
            k->hold_ms = 0;
            k->long_sent = 0;
            return 0;
        }
        if (!k->long_sent) {
            k->hold_ms = add_capped(k->hold_ms, elapsed_ms, INPUT_LONG_PRESS_MS);
            if (k->hold_ms >= INPUT_LONG_PRESS_MS) {
                k->long_sent = 1;
                return long_key;
            }
        }
        return 0;
    }
    {
        uint32_t event = ((last & key) && !k->long_sent) ? key : 0u;
        k->hold_ms = 0;
        k->long_sent = 0;
        return event;
    }
}

static uint16_t repeat_interval_ms(uint16_t hold_ms) {
    if (hold_ms >= INPUT_REPEAT_STAGE3_MS) {
        return INPUT_REPEAT_STAGE3_INTERVAL_MS;
    }
    if (hold_ms >= INPUT_REPEAT_STAGE2_MS) {
        return INPUT_REPEAT_STAGE2_INTERVAL_MS;
    }
    return INPUT_REPEAT_STAGE1_MS;
}

static uint32_t repeat_event(uint32_t now, uint32_t last, uint32_t key, input_repeat_state_t *k,
                             uint16_t elapsed_ms) {
    uint16_t before;

    if (!(now & key) || !(last & key)) {
        k->hold_ms = 0;
        k->repeat_ms = 0;
        return 0;
    }
    before = k->hold_ms;
    k->hold_ms = add_capped(k->hold_ms, elapsed_ms, INPUT_REPEAT_STAGE3_MS);
    if (k->hold_ms < INPUT_REPEAT_START_MS) {
        return 0;
    }
    if (before < INPUT_REPEAT_START_MS) {
        k->repeat_ms = 0;   // the first repeat comes right at the start delay
        return key | KEY_REPEAT;
    }
    k->repeat_ms = (uint16_t)(k->repeat_ms + elapsed_ms);
    if (k->repeat_ms >= repeat_interval_ms(k->hold_ms)) {
        k->repeat_ms = 0;
        return key | KEY_REPEAT;
    }
    return 0;
}

uint32_t input_step(input_state_t *st, uint32_t raw, uint16_t elapsed_ms) {
    uint32_t now = debounce(st, raw);
    uint32_t long_mask = 0;
    uint32_t events;

    for (uint8_t i = 0; i < INPUT_LONG_KEY_COUNT; ++i) {
        long_mask |= long_keys[i][0];
    }
    if (!st->initialized) {
        st->initialized = 1;
        st->guard_polls = INPUT_STARTUP_GUARD_POLLS;
        st->startup_block = 0;
        st->last = now;
        return 0;
    }
    // Keys still held from the power-on combination are ignored until released.
    if (st->guard_polls) {
        --st->guard_polls;
        st->startup_block |= now & long_mask;
        st->last = now;
        return 0;
    }
    st->startup_block &= now;
    now &= ~st->startup_block;
    st->last &= ~st->startup_block;

    events = now & ~st->last & ~long_mask;
    for (uint8_t i = 0; i < INPUT_LONG_KEY_COUNT; ++i) {
        events |= short_long_event(now, st->last, long_keys[i][0], long_keys[i][1], &st->longs[i], elapsed_ms);
    }
    for (uint8_t i = 0; i < INPUT_REPEAT_KEY_COUNT; ++i) {
        events |= repeat_event(now, st->last, repeat_keys[i], &st->repeats[i], elapsed_ms);
    }
    st->last = now;
    return events;
}
