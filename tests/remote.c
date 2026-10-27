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
static uint32_t out_budget = 0xFFFFFFFFu;   // bytes the "host" accepts before it stops reading
static unsigned out_calls_after_fail;
static uint8_t capture(const uint8_t *data, uint16_t len) {
    if (out_len + len > out_budget) {
        ++out_calls_after_fail;
        return 0;
    }
    assert(out_len + len <= sizeof(out_buf));
    memcpy(out_buf + out_len, data, len);
    out_len += len;
    return 1;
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
static uint8_t gen_busy;
static uint32_t last_key;
static uint8_t meter_mode = DMM_MODE_ACV;
static uint8_t meter_hazard = 2;
static uint8_t meter_valid = 1;
static uint8_t scope_run;
static uint8_t stats_reset;
static unsigned activity;

void ui_remote_activity(void) { ++activity; }
uint8_t ui_remote_screen(void) { return screen; }
void ui_remote_set_screen(uint8_t s) { screen = s; }
void ui_remote_meter(ui_remote_meter_t *m) {
    m->valid = meter_valid; m->numeric = meter_valid; m->mode = meter_mode;
    m->value = meter_valid ? "12.345" : ""; m->unit = meter_valid ? "V" : "";
    m->raw = meter_valid ? "12.400" : ""; m->raw_unit = meter_valid ? "V" : "";
    m->hold = 0; m->rel = 1; m->range_locked = 1; m->hazard = meter_hazard;
}
ui_remote_status_t ui_remote_set_meter_mode(uint8_t mode) { meter_mode = mode; return UI_REMOTE_OK; }
void ui_remote_stats(ui_remote_stats_t *st) {
    st->valid = 1; st->count = 42; st->unit = "V";
    strcpy(st->min, "1.000"); strcpy(st->avg, "1.500"); strcpy(st->max, "2.000");
}
void ui_remote_stats_reset(void) { stats_reset = 1; }
static uint8_t flags[3];
ui_remote_status_t ui_remote_meter_flag(uint8_t flag, uint8_t on) {
    if (screen != UI_REMOTE_DMM) return UI_REMOTE_E_STATE;
    flags[flag] = on;
    return UI_REMOTE_OK;
}
void ui_remote_gen(ui_remote_gen_t *g) { *g = gen; }
ui_remote_status_t ui_remote_set_gen(const ui_remote_gen_t *in, uint8_t fields) {
    if (gen_busy) return UI_REMOTE_E_BUSY;
    if ((fields & UI_REMOTE_GEN_FREQ) && (in->freq_hz < 1 || in->freq_hz > 2000000)) return UI_REMOTE_E_RANGE;
    if ((fields & UI_REMOTE_GEN_AMP) && (in->amp_tenths_v < 1 || in->amp_tenths_v > 33)) return UI_REMOTE_E_RANGE;
    if ((fields & UI_REMOTE_GEN_DUTY) && (in->duty_percent < 1 || in->duty_percent > 100)) return UI_REMOTE_E_RANGE;
    gen = *in; gen_fields = fields; return UI_REMOTE_OK;
}
ui_remote_status_t ui_remote_scope_run(uint8_t run) {
    if (screen != UI_REMOTE_SCOPE) return UI_REMOTE_E_STATE;
    scope_run = run;
    return UI_REMOTE_OK;
}
uint8_t ui_remote_scope_running(void) { return scope_run; }
uint8_t ui_remote_wave_begin(uint32_t *size) { if (screen != UI_REMOTE_SCOPE) return 0; *size = 1000; return 1; }
uint8_t ui_remote_wave_read(uint32_t offset, uint8_t *dst, uint16_t len) {
    for (uint16_t i = 0; i < len; ++i) dst[i] = (uint8_t)('a' + (offset + i) % 26u);
    return 1;
}
void ui_remote_system(ui_remote_system_t *st) {
    st->load_pct = 37; st->load_peak_pct = 52; st->render_ms_x10 = 123; st->frame_ms_x10 = 450;
    st->battery_mv = 3950; st->battery_pct = 80; st->charging = 0;
}
const char *ui_remote_version(void) { return "v2026.10.1-u1"; }
const char *ui_remote_hw(void) { return "HW4.0"; }
void ui_handle_keys(uint32_t events) { last_key = events; }
uint8_t screenshot_render_current(uint32_t offset, uint8_t *dst, uint16_t len) {
    for (uint16_t i = 0; i < len; ++i) dst[i] = (uint8_t)(offset + i);
    return 1;
}
uint32_t screenshot_rle_size(void) { return 300; }
uint8_t screenshot_rle_render(uint32_t offset, uint8_t *dst, uint16_t len) {
    for (uint16_t i = 0; i < len; ++i) dst[i] = (uint8_t)(offset + i + 7u);
    return 1;
}
static uint16_t meter_seq;
uint16_t ui_remote_meter_seq(void) { return meter_seq; }
static ui_remote_log_t log_state = {0, 1, 0, 0};
static uint8_t log_store_fails;
void ui_remote_log(ui_remote_log_t *out) { *out = log_state; }
ui_remote_status_t ui_remote_log_start(uint16_t interval_s) {
    if (interval_s < 1 || interval_s > 3600) return UI_REMOTE_E_RANGE;
    if (screen != UI_REMOTE_DMM) return UI_REMOTE_E_STATE;
    log_state.active = 1; log_state.interval_s = interval_s; log_state.samples = 0;
    return UI_REMOTE_OK;
}
ui_remote_status_t ui_remote_log_stop(void) {
    log_state.active = 0;
    if (log_store_fails) return UI_REMOTE_E_STORAGE;
    ++log_state.files;
    return UI_REMOTE_OK;
}
static uint8_t bode_points;
uint8_t ui_remote_bode_begin(uint32_t *size) { if (!bode_points) return 0; *size = 26u * bode_points; return 1; }
uint8_t ui_remote_bode_read(uint32_t offset, uint8_t *dst, uint16_t len) {
    for (uint16_t i = 0; i < len; ++i) dst[i] = (uint8_t)('0' + (offset + i) % 10u);
    return 1;
}

// multimeter extras and ARB upload
static ui_remote_tools_t tools = {.tol = "OFF"};
static uint16_t tol_set = 0xFFFF;
void ui_remote_tools(ui_remote_tools_t *out) { *out = tools; }
ui_remote_status_t ui_remote_set_tolerance(uint16_t tenths_pct) {
    if (tenths_pct != 0 && tenths_pct != 5 && tenths_pct != 50) return UI_REMOTE_E_RANGE;
    tol_set = tenths_pct;
    return UI_REMOTE_OK;
}
static uint16_t arb_expected, arb_got, arb_loaded;
static uint8_t arb_buf[2048];
ui_remote_status_t ui_remote_arb_begin(uint16_t count) {
    if (count < 2 || count > 2048) return UI_REMOTE_E_RANGE;
    arb_expected = count;
    arb_got = 0;
    return UI_REMOTE_OK;
}
ui_remote_status_t ui_remote_arb_data(const uint8_t *samples, uint16_t count) {
    if (!arb_expected) return UI_REMOTE_E_STATE;
    if (arb_got + count > arb_expected) { arb_expected = 0; return UI_REMOTE_E_RANGE; }
    memcpy(arb_buf + arb_got, samples, count);
    arb_got = (uint16_t)(arb_got + count);
    return UI_REMOTE_OK;
}
ui_remote_status_t ui_remote_arb_end(void) {
    if (!arb_expected) return UI_REMOTE_E_STATE;
    if (arb_got != arb_expected) { arb_expected = 0; return UI_REMOTE_E_RANGE; }
    arb_loaded = arb_got;
    arb_expected = 0;
    return UI_REMOTE_OK;
}
ui_remote_status_t ui_remote_arb_save(uint8_t *index) {
    if (!arb_loaded) return UI_REMOTE_E_STATE;
    *index = 7;
    return UI_REMOTE_OK;
}
void ui_remote_arb(ui_remote_arb_t *out) {
    out->count = arb_loaded;
    out->from_usb = 1;
    out->pending = arb_expected ? (uint16_t)(arb_expected - arb_got) : 0u;
}

static void test_meter_extras_and_arb(void) {
    assert(!strcmp(run("MEAS:TOL 5"), "OK\n") && tol_set == 50);
    assert(!strcmp(run("MEAS:TOL 0.5%"), "OK\n") && tol_set == 5);
    assert(!strcmp(run("MEAS:TOL OFF"), "OK\n") && tol_set == 0);
    assert(!strcmp(run("MEAS:TOL 3"), "ERR out of range\n"));
    assert(!strcmp(run("MEAS:TOL much"), "ERR bad number\n"));
    assert(!strcmp(run("MEAS:TOL?"), "TOL=OFF DEV=- SORT=NONE\n"));
    strcpy(tools.tol, "5%");
    tools.dev_valid = 1;
    strcpy(tools.dev, "+0.66%");
    tools.sort = 1;
    assert(!strcmp(run("MEAS:TOL?"), "TOL=5% DEV=+0.66% SORT=PASS\n"));
    assert(!strcmp(run("MEAS:ESERIES?"), "NONE\n"));
    tools.eseries_valid = 1;
    strcpy(tools.e24, "4.7k");
    strcpy(tools.e96, "4.64k");
    assert(!strcmp(run("MEAS:ESERIES?"), "E24=4.7k E96=4.64k\n"));
    assert(!strcmp(run("MEAS:BREAKS?"), "NONE\n"));
    tools.breaks_armed = 1;
    tools.breaks = 3;
    assert(!strcmp(run("MEAS:BREAKS?"), "3\n"));

    assert(!strcmp(run("ARB?"), "N=0 SRC=NONE\n"));
    assert(!strcmp(run("ARB:DATA 00FF"), "ERR not available now\n"));
    assert(!strcmp(run("ARB:SAVE"), "ERR not available now\n"));
    assert(!strcmp(run("ARB:LOAD 1"), "ERR out of range\n"));
    assert(!strcmp(run("ARB:LOAD 4"), "OK\n"));
    assert(!strcmp(run("ARB:DATA 00ff"), "OK\n"));
    assert(!strcmp(run("ARB:DATA 0G"), "ERR bad number\n"));
    assert(!strcmp(run("ARB:DATA 123"), "ERR bad number\n"));   // odd number of digits
    assert(!strcmp(run("ARB:DATA 8040"), "OK\n"));
    assert(arb_buf[0] == 0x00 && arb_buf[1] == 0xFF && arb_buf[2] == 0x80 && arb_buf[3] == 0x40);
    assert(!strcmp(run("ARB:END"), "OK\n") && arb_loaded == 4);
    assert(!strcmp(run("ARB?"), "N=4 SRC=USB\n"));
    assert(!strcmp(run("ARB:SAVE"), "OK ARB_07.CSV\n"));
    // more samples than announced, and a short upload
    assert(!strcmp(run("ARB:LOAD 2"), "OK\n"));
    assert(!strcmp(run("ARB:DATA 010203"), "ERR out of range\n"));
    assert(!strcmp(run("ARB:END"), "ERR not available now\n"));
    assert(!strcmp(run("ARB:LOAD 3"), "OK\n"));
    assert(!strcmp(run("ARB:DATA 01"), "OK\n"));
    assert(!strcmp(run("ARB:END"), "ERR out of range\n"));
    // 40 samples is the most one line carries (and fits the 95-byte limit)
    {
        char line[96] = "ARB:DATA ";
        for (int i = 0; i < 40; ++i) strcat(line, "7F");
        assert(strlen(line) == 89);
        assert(!strcmp(run("ARB:LOAD 41"), "OK\n"));
        assert(!strcmp(run(line), "OK\n"));
        strcat(line, "7F");   // 41 samples: over the per-line limit
        assert(!strcmp(run(line), "ERR bad number\n"));
    }
    // back to the state the golden fixture describes
    memset(&tools, 0, sizeof(tools));
    strcpy(tools.tol, "OFF");
    arb_loaded = 0;
    arb_expected = 0;
}

static void check_block(const char *reply, uint32_t expect_len) {
    assert(reply[0] == '#');
    uint8_t digits = (uint8_t)(reply[1] - '0');
    char num[12] = {0};
    memcpy(num, reply + 2, digits);
    assert((uint32_t)atol(num) == expect_len);
    assert(out_len == 2u + digits + expect_len + 1u && out_buf[out_len - 1] == '\n');
}

static uint32_t num(const char *s, uint8_t scale, const char *unit) {
    uint32_t v = 0xDEADBEEFu;
    return remote_parse_number(s, scale, unit, &v) ? v : 0xFFFFFFFFu;
}

// Every golden line in tests/fixtures/remote_replies.txt must match.
static void check_fixture(void) {
    FILE *f = fopen("tests/fixtures/remote_replies.txt", "r");
    char line[256];
    unsigned checked = 0;
    assert(f);
    while (fgets(line, sizeof(line), f)) {
        char *tab = strchr(line, '\t');
        if (line[0] == '#' || !tab) continue;
        *tab = 0;
        char *expect = tab + 1;
        expect[strcspn(expect, "\r\n")] = 0;
        const char *got = run(line);
        if (strlen(got) == 0 || strcmp(got + strlen(got) - 1, "\n") || strncmp(got, expect, strlen(expect)) ||
            strlen(got) != strlen(expect) + 1) {
            fprintf(stderr, "fixture mismatch for '%s':\n  want '%s'\n  got  '%s'\n", line, expect, got);
            assert(0);
        }
        ++checked;
    }
    fclose(f);
    assert(checked >= 10);
}

static void test_parse_number(void) {
    assert(num("1234", 0, "HZ") == 1234);
    assert(num("2.5k", 0, "HZ") == 2500);
    assert(num("2.5kHz", 0, "HZ") == 2500);
    assert(num("1M", 0, "HZ") == 1000000);
    assert(num("1.5000M", 0, "HZ") == 1500000);     // used to overflow
    assert(num("1.23456M", 0, "HZ") == 1234560);
    assert(num("0.12345M", 0, "HZ") == 123450);
    assert(num("123456hz", 0, "HZ") == 123456);
    assert(num(".5", 0, "HZ") == 1);                // rounds half up
    assert(num("0.4", 0, "HZ") == 0);
    assert(num("3.3", 1, "V") == 33);
    assert(num("3.3V", 1, "V") == 33);
    assert(num("500m", 1, "V") == 5);
    assert(num("2,5", 1, "V") == 25);
    assert(num("25%", 0, "%") == 25);
    assert(num("4294967295", 0, 0) == 4294967295u);
    assert(num("4294967296", 0, 0) == 0xFFFFFFFFu); // overflow rejected
    assert(num("9999999999", 0, 0) == 0xFFFFFFFFu);
    assert(num("5000M", 0, "HZ") == 0xFFFFFFFFu);
    assert(num("25Hz", 0, "%") == 0xFFFFFFFFu);     // wrong unit for the command
    assert(num("1kV", 0, "HZ") == 0xFFFFFFFFu);
    assert(num("-5", 0, 0) == 0xFFFFFFFFu);
    assert(num("", 0, 0) == 0xFFFFFFFFu);
    assert(num("abc", 0, 0) == 0xFFFFFFFFu);
    assert(num("1.2.3", 0, 0) == 0xFFFFFFFFu);
    assert(num("7   ", 0, 0) == 7);
}

static void test_line_assembly(void) {
    remote_line_t st = {0};
    out_len = 0;
    // CRLF, split across chunks, blank lines ignored
    assert(remote_feed(&st, (const uint8_t *)"*ID", 3, capture) == 0);
    assert(remote_feed(&st, (const uint8_t *)"N?\r\n\n\r", 6, capture) == 1);
    out_buf[out_len] = 0;
    assert(!strcmp((const char *)out_buf, "OpenScope,F2C23T,HW4.0,v2026.10.1-u1\n"));

    // two commands in one chunk
    out_len = 0;
    assert(remote_feed(&st, (const uint8_t *)"SCREEN?\nSCOPE:RUN?\n", 19, capture) == 2);
    out_buf[out_len] = 0;
    assert(!strcmp((const char *)out_buf, "DMM\n0\n"));

    // overflow: one error, then the parser recovers
    char big[REMOTE_LINE_MAX + 20];
    memset(big, 'A', sizeof(big));
    out_len = 0;
    assert(remote_feed(&st, (const uint8_t *)big, sizeof(big), capture) == 0);
    assert(remote_feed(&st, (const uint8_t *)"\nSCREEN?\n", 9, capture) == 2);
    out_buf[out_len] = 0;
    assert(!strcmp((const char *)out_buf, "ERR line too long\nDMM\n"));

    // exactly REMOTE_LINE_MAX-1 characters still fit
    char fit[REMOTE_LINE_MAX];
    memset(fit, ' ', sizeof(fit));
    memcpy(fit + sizeof(fit) - 1 - 7, "SCREEN?", 7);
    fit[sizeof(fit) - 1] = '\n';
    out_len = 0;
    assert(remote_feed(&st, (const uint8_t *)fit, sizeof(fit), capture) == 1);
    out_buf[out_len] = 0;
    assert(!strcmp((const char *)out_buf, "DMM\n"));
}

static void test_stream(void) {
    screen = UI_REMOTE_DMM;
    meter_seq = 5;
    assert(!strcmp(run("MEAS:STREAM?"), "0\n"));
    out_len = 0;
    assert(!remote_stream_poll(capture) && out_len == 0);      // off: nothing unsolicited
    assert(!strcmp(run("MEAS:STREAM ON"), "OK\n"));
    assert(!strcmp(run("MEAS:STREAM?"), "1\n"));
    out_len = 0;
    assert(!remote_stream_poll(capture) && out_len == 0);      // no new reading yet
    ++meter_seq;
    assert(remote_stream_poll(capture));
    out_buf[out_len] = 0;
    assert(!strcmp((const char *)out_buf, "=12.345;V;ACV;RLD;1.000;1.500;2.000;V;42;DMM\n"));
    out_len = 0;
    assert(!remote_stream_poll(capture) && out_len == 0);      // one line per reading
    meter_seq += 3;                                            // readings missed while busy: one line
    assert(remote_stream_poll(capture) && !remote_stream_poll(capture));
    remote_stream_stop();                                      // port closed
    ++meter_seq;
    assert(!remote_stream_poll(capture));
    assert(!strncmp(run("MEAS:STREAM maybe"), "ERR", 3));
    assert(!strcmp(run("MEAS:STREAM off"), "OK\n"));
}

static void test_log_and_blocks(void) {
    screen = UI_REMOTE_GEN;
    assert(!strcmp(run("LOG:START"), "ERR not available now\n"));
    screen = UI_REMOTE_DMM;
    assert(!strcmp(run("LOG?"), "REC=0 INT=1 N=0 FILES=0\n"));
    assert(!strcmp(run("LOG:START 5s"), "OK\n") && log_state.interval_s == 5);
    assert(!strcmp(run("LOG:START"), "OK\n") && log_state.interval_s == 1);   // default 1 s
    assert(!strcmp(run("LOG:START 0"), "ERR out of range\n"));
    assert(!strcmp(run("LOG:START 5k"), "ERR out of range\n"));
    assert(!strcmp(run("LOG:START soon"), "ERR bad number\n"));
    log_state.samples = 1234;
    assert(!strcmp(run("LOG?"), "REC=1 INT=1 N=1234 FILES=0\n"));
    assert(!strcmp(run("LOG:STOP"), "OK\n") && !log_state.active && log_state.files == 1);
    log_store_fails = 1;
    assert(!strcmp(run("LOG:STOP"), "ERR storage (drive busy or full)\n"));
    log_store_fails = 0;

    assert(!strncmp(run("BODE?"), "ERR no Bode results", 19));
    bode_points = 3;
    run("BODE?");
    check_block((const char *)out_buf, 78);
    assert(out_buf[4] == '0' && out_buf[5] == '1');

    run("SCREENSHOT:RLE?");
    check_block((const char *)out_buf, 300);
    assert(out_buf[5] == 7);
}

static void test_host_stops_reading(void) {
    // The host disappears after 1000 bytes of a 153 KB screenshot: the reply
    // must stop at the first failed write instead of pushing every chunk.
    out_budget = 1000;
    out_calls_after_fail = 0;
    run("SCREENSHOT?");
    assert(out_calls_after_fail == 1);
    out_budget = 0xFFFFFFFFu;
    // the next command starts with a clean state
    assert(!strcmp(run("SCREEN?"), "DMM\n"));
}

int main(void) {
    test_parse_number();
    check_fixture();
    test_line_assembly();
    test_host_stops_reading();
    test_stream();
    test_log_and_blocks();
    test_meter_extras_and_arb();

    assert(!strcmp(run("  *idn?  "), "OpenScope,F2C23T,HW4.0,v2026.10.1-u1\n"));
    assert(strstr(run("HELP"), "MEAS?") && strstr((const char *)out_buf, "\nOK\n"));

    assert(!strcmp(run("screen gen"), "OK\n") && screen == UI_REMOTE_GEN);
    assert(!strncmp(run("SCREEN FOO"), "ERR", 3));
    assert(!strcmp(run("MEAS:REL ON"), "ERR not available now\n"));   // not on the DMM screen
    screen = UI_REMOTE_DMM;

    assert(!strcmp(run("MEAS:MODE dcv"), "OK\n") && meter_mode == DMM_MODE_DCV);
    assert(!strcmp(run("MEAS:MODE?"), "DCV\n"));
    assert(!strcmp(run("MEAS:MODE DCMA"), "OK\n") && meter_mode == DMM_MODE_DC_LO_CURR);
    assert(!strcmp(run("MEAS:STAT:RESET"), "OK\n") && stats_reset);
    meter_hazard = 1;
    assert(!strcmp(run("MEAS:ALL?"), "12.345;V;DCMA;RLW;1.000;1.500;2.000;V;42;DMM\n"));
    meter_hazard = 0;
    meter_valid = 0;
    assert(!strcmp(run("MEAS?"), "NONE\n"));
    assert(!strcmp(run("MEAS:RAW?"), "NONE\n"));
    assert(!strcmp(run("MEAS:ALL?"), ";;DCMA;RL;1.000;1.500;2.000;V;42;DMM\n"));
    meter_valid = 1;

    assert(!strcmp(run("MEAS:LOCK ON"), "OK\n") && flags[UI_REMOTE_FLAG_LOCK] == 1);
    assert(!strcmp(run("MEAS:HOLD off"), "OK\n") && flags[UI_REMOTE_FLAG_HOLD] == 0);
    assert(!strcmp(run("MEAS:REL 1"), "OK\n") && flags[UI_REMOTE_FLAG_REL] == 1);
    assert(!strncmp(run("MEAS:REL maybe"), "ERR", 3));

    screen = UI_REMOTE_GEN;
    assert(!strcmp(run("GEN:FREQ 2.5k"), "OK\n") && gen.freq_hz == 2500 && gen_fields == UI_REMOTE_GEN_FREQ);
    assert(!strcmp(run("GEN:FREQ 1M"), "OK\n") && gen.freq_hz == 1000000);
    assert(!strcmp(run("GEN:FREQ 1.5000M"), "OK\n") && gen.freq_hz == 1500000);
    assert(!strcmp(run("GEN:FREQ 123456Hz"), "OK\n") && gen.freq_hz == 123456);
    assert(!strcmp(run("GEN:FREQ 3M"), "ERR out of range\n") && gen.freq_hz == 123456);
    assert(!strcmp(run("GEN:FREQ 0.4"), "ERR out of range\n"));
    assert(!strcmp(run("GEN:FREQ abc"), "ERR bad number\n"));
    assert(!strcmp(run("GEN:FREQ 1kV"), "ERR bad number\n"));
    assert(!strcmp(run("GEN:AMP 2.5"), "OK\n") && gen.amp_tenths_v == 25);
    assert(!strcmp(run("GEN:AMP 1V"), "OK\n") && gen.amp_tenths_v == 10);
    assert(!strcmp(run("GEN:AMP 5"), "ERR out of range\n"));
    assert(!strcmp(run("GEN:AMP 900"), "ERR out of range\n"));       // no uint8 wrap-around
    assert(!strcmp(run("GEN:DUTY 25%"), "OK\n") && gen.duty_percent == 25);
    assert(!strcmp(run("GEN:DUTY 25Hz"), "ERR bad number\n"));
    assert(!strcmp(run("GEN:DUTY 101"), "ERR out of range\n"));
    assert(!strcmp(run("GEN:DUTY 300"), "ERR out of range\n"));      // 300 must not wrap to 44
    assert(!strcmp(run("GEN:WAVE tri"), "OK\n") && gen.wave == SIGGEN_WAVE_TRIANGLE);
    assert(!strcmp(run("GEN:WAVE stepdn"), "OK\n") && gen.wave == SIGGEN_WAVE_REV_STEP);
    assert(!strncmp(run("GEN:WAVE banana"), "ERR", 3));
    assert(!strcmp(run("GEN:OUT ON"), "OK\n") && gen.output_on == 1);
    assert(!strcmp(run("GEN:OUT off"), "OK\n") && gen.output_on == 0);
    assert(!strcmp(run("GEN:BOGUS 1"), "ERR unknown command, try HELP\n"));
    gen_busy = 1;
    assert(!strcmp(run("GEN:FREQ 1k"), "ERR busy (Bode sweep running)\n"));
    gen_busy = 0;

    // physical arrow names map onto the swapped key constants
    assert(!strcmp(run("KEY UP"), "OK\n") && last_key == KEY_DOWN);
    assert(!strcmp(run("KEY down"), "OK\n") && last_key == KEY_UP);
    assert(!strcmp(run("KEY SAVE LONG"), "OK\n") && last_key == KEY_SAVE_LONG);
    assert(!strcmp(run("KEY F1"), "OK\n") && last_key == KEY_MOVE);
    assert(!strncmp(run("KEY OK LONG"), "ERR", 3));
    assert(!strncmp(run("KEY OK SHORT"), "ERR", 3));
    assert(!strncmp(run("KEY NOPE"), "ERR", 3));

    assert(!strncmp(run("WAVE?"), "ERR", 3));
    assert(!strcmp(run("SCOPE:RUN"), "ERR not available now\n"));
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

#if HW_TARGET_HW40
    assert(!strncmp(run("BOOTLOADER"), "ERR", 3) && boot_requests == 0);
    assert(!strncmp(run("BOOTLOADER now"), "ERR", 3) && boot_requests == 0);
    assert(!strcmp(run("BOOTLOADER CONFIRM"), "OK entering bootloader\n") && boot_requests == 1);
#else
    assert(!strcmp(run("BOOTLOADER CONFIRM"), "ERR not supported on this hardware\n") && boot_requests == 0);
#endif
    assert(!strcmp(run(""), ""));
    assert(!strcmp(run("   "), ""));
    puts("remote protocol: parser, line assembly, host loss, queries, settings, keys, blocks and errors passed (HW4="
#if HW_TARGET_HW40
         "1)"
#else
         "0)"
#endif
    );
    return 0;
}
