// Key event state machine (src/input.c): debounce, startup guard, short/long
// presses and accelerating repeat, driven by a simulated 20 ms poll.
#include "../src/input.h"
#include "../src/board.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { POLL = 20 };

static input_state_t st;
static unsigned t_ms;

static uint32_t poll(uint32_t raw) {
    t_ms += POLL;
    return input_step(&st, raw, POLL);
}

// Polls `ms` of time with `raw` held; returns the OR of all events.
static uint32_t hold(uint32_t raw, unsigned ms) {
    uint32_t ev = 0;
    for (unsigned t = 0; t < ms; t += POLL) ev |= poll(raw);
    return ev;
}

static void reset(void) {
    memset(&st, 0, sizeof(st));
    t_ms = 0;
    hold(0, 400);   // past the startup guard
}

static void test_startup_guard(void) {
    memset(&st, 0, sizeof(st));
    // F2 held through power-on: no event at all, also not on release
    assert(hold(KEY_F2, 1000) == 0);
    assert(hold(0, 100) == 0);
    // after release the key works normally
    hold(KEY_F2, 100);
    assert(hold(0, 100) == KEY_F2);
}

static void test_debounce(void) {
    reset();
    // a single-poll glitch is ignored
    assert(poll(KEY_OK) == 0);
    assert(hold(0, 100) == 0);
    // a press shows after it was stable for the debounce window
    uint32_t ev = 0;
    unsigned polls = 0;
    while (!(ev & KEY_OK) && polls < 10) { ev |= poll(KEY_OK); ++polls; }
    assert(ev == KEY_OK && polls == INPUT_DEBOUNCE_POLLS + 1u);
    assert(hold(KEY_OK, 500) == 0);       // plain keys fire once per press
    hold(0, 100);
}

static void test_short_and_long(void) {
    reset();
    // short: reported on release only
    assert(hold(KEY_MOVE, 200) == 0);
    assert(hold(0, 100) == KEY_MOVE);
    // long: one *_LONG event at 700 ms, nothing on release
    uint32_t ev = 0;
    unsigned at = 0;
    for (unsigned t = 0; t < 1500; t += POLL) {
        uint32_t e = poll(KEY_SAVE);
        if ((e & KEY_SAVE_LONG) && !at) at = t + POLL;
        ev |= e;
    }
    assert(ev == KEY_SAVE_LONG);
    assert(at >= INPUT_LONG_PRESS_MS && at <= INPUT_LONG_PRESS_MS + 3u * POLL);   // + debounce
    assert(hold(0, 100) == 0);
}

static void test_repeat_schedule(void) {
    reset();
    unsigned times[64];
    unsigned n = 0;
    unsigned press = 0;
    for (unsigned t = 0; t < 3000 && n < 64; t += POLL) {
        uint32_t e = poll(KEY_UP);
        if ((e & KEY_UP) && !(e & KEY_REPEAT)) {
            assert(!press);
            press = t;
        }
        if (e & KEY_REPEAT) times[n++] = t;
    }
    // first repeat right at the start delay after the press, then 160 / 80 / 40 ms
    assert(times[0] - press >= INPUT_REPEAT_START_MS - POLL && times[0] - press <= INPUT_REPEAT_START_MS + POLL);
    assert(times[1] - times[0] == INPUT_REPEAT_STAGE1_MS);
    assert(times[n - 1] - times[n - 2] == INPUT_REPEAT_STAGE3_INTERVAL_MS);
    for (unsigned i = 1; i < n; ++i) assert(times[i] - times[i - 1] <= INPUT_REPEAT_STAGE1_MS);
    // releasing stops repeating (after the debounce window), a new press
    // starts from the slow stage again
    hold(0, (INPUT_DEBOUNCE_POLLS + 1u) * POLL);
    assert(hold(0, 200) == 0);
    hold(KEY_UP, 100);
    assert(!(hold(KEY_UP, INPUT_REPEAT_START_MS - 200) & KEY_REPEAT));
    hold(0, 100);
}

static void test_independent_keys(void) {
    reset();
    // holding an arrow does not swallow a soft key released meanwhile
    hold(KEY_LEFT | KEY_F3, 200);
    uint32_t ev = hold(KEY_LEFT, 60);
    assert(ev & KEY_F3);
    hold(0, 100);
}

int main(void) {
    test_startup_guard();
    test_debounce();
    test_short_and_long();
    test_repeat_schedule();
    test_independent_keys();
    puts("input: startup guard, debounce, short/long presses and repeat schedule passed");
    return 0;
}
