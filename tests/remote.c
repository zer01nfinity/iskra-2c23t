#define REMOTE_HOST_TEST 1
static unsigned boot_requests;
static void remote_enter_bootloader(void) { ++boot_requests; }
#include "../src/remote.c"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- capture of everything the protocol writes ----
static uint8_t out_buf[300000];
static uint32_t out_len;
static void capture(const uint8_t *data, uint16_t len) {
    assert(out_len + len <= sizeof(out_buf));
    memcpy(out_buf + out_len, data, len);
    out_len += len;
}
static const char *run(const char *cmd) {
    static char line[128];
    strcpy(line, cmd);
    out_len = 0;
    remote_execute(line, capture);
    out_buf[out_len] = 0;
    return (const char *)out_buf;
}

// ---- stubs of the firmware side ----
static uint8_t screen = UI_REMOTE_DMM;
static ui_remote_gen_t gen = {SIGGEN_WAVE_SINE, 1000, 50, 33, 0, 0, 0};
static uint8_t gen_fields;
static uint32_t last_key;
static uint8_t meter_mode;
static uint8_t scope_run;
static uint8_t stats_reset;

uint8_t ui_remote_screen(void) { return screen; }
void ui_remote_set_screen(uint8_t s) { screen = s; }
void ui_remote_meter(ui_remote_meter_t *m) {
    m->valid = 1; m->numeric = 1; m->mode = meter_mode; m->value = "12.345"; m->unit = "V";
    m->hold = 0; m->rel = 1; m->range_locked = 1;
}
uint8_t ui_remote_set_meter_mode(uint8_t mode) { meter_mode = mode; return 1; }
void ui_remote_stats(ui_remote_stats_t *st) {
    st->valid = 1; st->count = 42; st->unit = "V";
    strcpy(st->min, "1.000"); strcpy(st->avg, "1.500"); strcpy(st->max, "2.000");
}
void ui_remote_stats_reset(void) { stats_reset = 1; }
static uint8_t flags[3];
uint8_t ui_remote_meter_flag(uint8_t flag, uint8_t on) { flags[flag] = on; return 1; }
void ui_remote_gen(ui_remote_gen_t *g) { *g = gen; }
uint8_t ui_remote_set_gen(const ui_remote_gen_t *in, uint8_t fields) {
    if ((fields & UI_REMOTE_GEN_FREQ) && (in->freq_hz < 1 || in->freq_hz > 2000000)) return 0;
    if ((fields & UI_REMOTE_GEN_AMP) && (in->amp_tenths_v < 1 || in->amp_tenths_v > 33)) return 0;
    gen = *in; gen_fields = fields; return 1;
}
void ui_remote_scope_run(uint8_t run) { scope_run = run; }
uint8_t ui_remote_scope_running(void) { return scope_run; }
uint8_t ui_remote_wave_begin(uint32_t *size) { if (screen != UI_REMOTE_SCOPE) return 0; *size = 1000; return 1; }
uint8_t ui_remote_wave_read(uint32_t offset, uint8_t *dst, uint16_t len) {
    for (uint16_t i = 0; i < len; ++i) dst[i] = (uint8_t)('a' + (offset + i) % 26u);
    return 1;
}
void ui_remote_refresh(void) {}
const char *ui_remote_version(void) { return "v2026.10.1-u1"; }
const char *ui_remote_hw(void) { return "HW4.0"; }
void ui_handle_keys(uint32_t events) { last_key = events; }
uint8_t screenshot_render_current(uint32_t offset, uint8_t *dst, uint16_t len) {
    for (uint16_t i = 0; i < len; ++i) dst[i] = (uint8_t)(offset + i);
    return 1;
}
uint8_t usb_cdc_connected(void) { return 0; }
uint16_t usb_cdc_read(uint8_t *dst, uint16_t max) { (void)dst; (void)max; return 0; }
uint8_t usb_cdc_write(const uint8_t *src, uint16_t len) { (void)src; (void)len; return 1; }

static void check_block(const char *reply, uint32_t expect_len) {
    assert(reply[0] == '#');
    uint8_t digits = (uint8_t)(reply[1] - '0');
    char num[12] = {0};
    memcpy(num, reply + 2, digits);
    assert((uint32_t)atol(num) == expect_len);
    assert(out_len == 2u + digits + expect_len + 1u && out_buf[out_len - 1] == '\n');
}

int main(void) {
    assert(!strcmp(run("*IDN?"), "OpenScope,F2C23T,HW4.0,v2026.10.1-u1\n"));
    assert(!strcmp(run("  *idn?  "), "OpenScope,F2C23T,HW4.0,v2026.10.1-u1\n"));
    assert(strstr(run("HELP"), "MEAS?") && strstr((const char *)out_buf, "\nOK\n"));

    assert(!strcmp(run("SCREEN?"), "DMM\n"));
    assert(!strcmp(run("screen gen"), "OK\n") && screen == UI_REMOTE_GEN);
    assert(!strncmp(run("SCREEN FOO"), "ERR", 3));

    assert(!strcmp(run("MEAS?"), "12.345 V AUTO REL LOCK\n"));
    assert(!strcmp(run("MEAS:MODE acv"), "OK\n") && meter_mode == 2);
    assert(!strcmp(run("MEAS:MODE?"), "ACV\n"));
    assert(!strncmp(run("MEAS:MODE CONT"), "ERR", 3));
    assert(!strcmp(run("MEAS:STAT?"), "1.000 1.500 2.000 V 42\n"));
    assert(!strcmp(run("MEAS:STAT:RESET"), "OK\n") && stats_reset);

    screen = UI_REMOTE_DMM;
    assert(!strcmp(run("MEAS:ALL?"), "12.345;V;ACV;RL;1.000;1.500;2.000;V;42;DMM\n"));
    assert(!strcmp(run("MEAS:LOCK ON"), "OK\n") && flags[UI_REMOTE_FLAG_LOCK] == 1);
    assert(!strcmp(run("MEAS:HOLD off"), "OK\n") && flags[UI_REMOTE_FLAG_HOLD] == 0);
    assert(!strcmp(run("MEAS:REL 1"), "OK\n") && flags[UI_REMOTE_FLAG_REL] == 1);
    assert(!strncmp(run("MEAS:REL maybe"), "ERR", 3));
    screen = UI_REMOTE_GEN;
    assert(!strcmp(run("GEN?"), "WAVE=SINE FREQ=1000 DUTY=50 AMP=3.3 OUT=OFF SWEEP=0 FM=0\n"));
    assert(!strcmp(run("GEN:FREQ 2.5k"), "OK\n") && gen.freq_hz == 2500 && gen_fields == UI_REMOTE_GEN_FREQ);
    assert(!strcmp(run("GEN:FREQ 1M"), "OK\n") && gen.freq_hz == 1000000);
    assert(!strcmp(run("GEN:FREQ 123456Hz"), "OK\n") && gen.freq_hz == 123456);
    assert(!strncmp(run("GEN:FREQ 3M"), "ERR", 3) && gen.freq_hz == 123456);
    assert(!strncmp(run("GEN:FREQ abc"), "ERR", 3));
    assert(!strcmp(run("GEN:AMP 2.5"), "OK\n") && gen.amp_tenths_v == 25);
    assert(!strcmp(run("GEN:AMP 1V"), "OK\n") && gen.amp_tenths_v == 10);
    assert(!strncmp(run("GEN:AMP 5"), "ERR", 3));
    assert(!strcmp(run("GEN:DUTY 25%"), "OK\n") && gen.duty_percent == 25);
    assert(!strncmp(run("GEN:DUTY 101"), "ERR", 3));
    assert(!strcmp(run("GEN:WAVE tri"), "OK\n") && gen.wave == SIGGEN_WAVE_TRIANGLE);
    assert(!strncmp(run("GEN:WAVE banana"), "ERR", 3));
    assert(!strcmp(run("GEN:OUT ON"), "OK\n") && gen.output_on == 1);
    assert(!strcmp(run("GEN:OUT off"), "OK\n") && gen.output_on == 0);

    // physical arrow names map onto the swapped key constants
    assert(!strcmp(run("KEY UP"), "OK\n") && last_key == KEY_DOWN);
    assert(!strcmp(run("KEY down"), "OK\n") && last_key == KEY_UP);
    assert(!strcmp(run("KEY SAVE LONG"), "OK\n") && last_key == KEY_SAVE_LONG);
    assert(!strcmp(run("KEY F1"), "OK\n") && last_key == KEY_MOVE);
    assert(!strncmp(run("KEY OK LONG"), "ERR", 3));
    assert(!strncmp(run("KEY NOPE"), "ERR", 3));

    assert(!strncmp(run("WAVE?"), "ERR", 3));
    screen = UI_REMOTE_SCOPE;
    run("WAVE?");
    check_block((const char *)out_buf, 1000);
    assert(out_buf[6] == 'a' && out_buf[6 + 26] == 'a');
    assert(!strcmp(run("SCOPE:STOP"), "OK\n") && scope_run == 0);
    assert(!strcmp(run("SCOPE:RUN"), "OK\n") && scope_run == 1);
    assert(!strcmp(run("SCOPE:RUN?"), "1\n"));

    run("SCREENSHOT?");
    check_block((const char *)out_buf, SCREENSHOT_FILE_SIZE);
    assert(out_buf[8] == 0 && out_buf[9] == 1);   // "#6153666" header then payload byte 0, 1

    assert(!strncmp(run("BOOTLOADER"), "ERR", 3) && boot_requests == 0);
    assert(!strncmp(run("BOOTLOADER now"), "ERR", 3) && boot_requests == 0);
    assert(!strcmp(run("BOOTLOADER CONFIRM"), "OK entering bootloader\n") && boot_requests == 1);
    assert(!strncmp(run("BOGUS"), "ERR", 3));
    assert(!strcmp(run(""), ""));
    puts("remote protocol: queries, settings, keys, binary blocks and errors passed");
    return 0;
}
