// Remote control over the USB virtual serial port.
//
// One command per line ("\n" or "\r"), one reply line per command (HELP is the
// only multi-line reply and ends with "OK"). Binary replies are SCPI blocks:
// "#<n><length><bytes>\n". Every error reply starts with "ERR".
//
// Layers:
//   remote_feed()     bytes -> lines (pure, host-tested)
//   remote_execute()  line -> command table -> handler -> reply
//   remote_poll()     USB glue, bounded work per main-loop pass
#include "remote.h"

#include "dmm_modes.h"
#include "fw_update.h"
#include "settings.h"
#include "screenshot.h"
#include "siggen.h"
#include "ui.h"
#include "usb_msc.h"

#include "board.h"

#include <stdint.h>

#ifndef HW_TARGET_HW40
#define HW_TARGET_HW40 0
#endif

enum {
    REMOTE_CHUNK = 256,
    REMOTE_LINES_PER_POLL = 4,   // leaves the main loop responsive under a command flood
};

static remote_out_fn_t out_fn;
static uint8_t out_failed;   // the host stopped reading: drop the rest of this reply
static uint8_t stream_on;    // MEAS:STREAM: push a line per new reading
static uint16_t stream_seq;

// ---------------------------------------------------------------------------
// text helpers
// ---------------------------------------------------------------------------

static char upper(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

static uint16_t str_len(const char *s) {
    uint16_t n = 0;
    while (s[n]) {
        ++n;
    }
    return n;
}

static uint8_t str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (upper(*a++) != upper(*b++)) {
            return 0;
        }
    }
    return *a == *b;
}

static void emit(const uint8_t *data, uint16_t len) {
    if (!out_failed && len && !out_fn(data, len)) {
        out_failed = 1;
    }
}

static void put(const char *s) {
    emit((const uint8_t *)s, str_len(s));
}

static void put_line(const char *s) {
    put(s);
    put("\n");
}

static void put_u32(uint32_t v) {
    char out[11];
    uint8_t n = sizeof(out) - 1u;
    out[n] = 0;
    do {
        out[--n] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    put(out + n);
}

static void put_tenths(uint32_t tenths) {
    char frac[3] = {'.', (char)('0' + tenths % 10u), 0};
    put_u32(tenths / 10u);
    put(frac);
}

static char *skip_spaces(char *s) {
    while (*s == ' ' || *s == '\t') {
        ++s;
    }
    return s;
}

// Splits "CMD ARG" in place; returns the argument (possibly empty).
static char *split_arg(char *s) {
    while (*s && *s != ' ' && *s != '\t') {
        ++s;
    }
    if (*s) {
        *s++ = 0;
    }
    return skip_spaces(s);
}

// Parses an unsigned decimal with an optional SI prefix (k, M, m) and an
// optional unit (`unit`, case-insensitive), returning value * 10^scale_digits
// rounded to an integer: "2.5k" -> 2500, "1.5000M" -> 1500000, "3.3V" -> 33.
// Works on a 9-significant-digit mantissa and a decimal exponent so no 64-bit
// division is needed.
uint8_t remote_parse_number(const char *s, uint8_t scale_digits, const char *unit, uint32_t *out) {
    uint32_t mantissa = 0;
    int8_t exp10 = (int8_t)scale_digits;
    uint8_t digits = 0;

    while (*s >= '0' && *s <= '9') {
        if (mantissa > 99999999u) {
            return 0;   // integer part beyond 10^9
        }
        mantissa = mantissa * 10u + (uint32_t)(*s++ - '0');
        ++digits;
    }
    if (*s == '.' || *s == ',') {
        ++s;
        while (*s >= '0' && *s <= '9') {
            if (mantissa <= 99999999u) {   // further digits are below the resolution
                mantissa = mantissa * 10u + (uint32_t)(*s - '0');
                --exp10;
            }
            ++s;
            ++digits;
        }
    }
    if (!digits) {
        return 0;
    }
    if (*s == 'k' || *s == 'K') {
        exp10 += 3;
        ++s;
    } else if (*s == 'M') {
        exp10 += 6;
        ++s;
    } else if (*s == 'm') {
        exp10 -= 3;
        ++s;
    }
    if (unit) {
        const char *u = unit;
        const char *p = s;
        while (*u && upper(*p) == upper(*u)) {
            ++p;
            ++u;
        }
        if (!*u) {
            s = p;
        }
    }
    if (*skip_spaces((char *)s)) {
        return 0;
    }

    if (exp10 >= 0) {
        uint64_t v = mantissa;
        while (exp10-- > 0) {
            v *= 10u;
            if (v > 0xFFFFFFFFull) {
                return 0;
            }
        }
        *out = (uint32_t)v;
    } else if (exp10 < -9) {
        *out = 0;
    } else {
        uint32_t div = 1;
        while (exp10++ < 0) {
            div *= 10u;
        }
        *out = (mantissa + div / 2u) / div;   // < 1.5e9, fits
    }
    return 1;
}

static uint8_t parse_on_off(const char *arg, uint8_t *out) {
    if (str_eq(arg, "ON") || str_eq(arg, "1")) {
        *out = 1;
        return 1;
    }
    if (str_eq(arg, "OFF") || str_eq(arg, "0")) {
        *out = 0;
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// name tables (single source: dmm_modes.h, siggen.h, ui.h)
// ---------------------------------------------------------------------------

#define REMOTE_NAME(id, name) name,
static const char *const screen_names[UI_REMOTE_SCREEN_COUNT] = {UI_REMOTE_SCREEN_LIST(REMOTE_NAME)};
static const char *const meter_names[DMM_MODE_COUNT] = {DMM_MODE_LIST(REMOTE_NAME)};
static const char *const wave_names[SIGGEN_WAVE_COUNT] = {SIGGEN_WAVE_LIST(REMOTE_NAME)};
#undef REMOTE_NAME

static int8_t find_name(const char *const *table, uint8_t count, const char *name) {
    for (uint8_t i = 0; i < count; ++i) {
        if (str_eq(table[i], name)) {
            return (int8_t)i;
        }
    }
    return -1;
}

static const char *name_or(const char *const *table, uint8_t count, uint8_t idx) {
    return table[idx < count ? idx : 0u];
}

typedef struct {
    const char *name;
    uint32_t key;
    uint32_t key_long;
} key_entry_t;

// Arrow names follow the physical buttons (KEY_UP is wired to the lower arrow).
static const key_entry_t keys[] = {
    {"MENU", KEY_MENU, 0},       {"OK", KEY_OK, 0},
    {"UP", KEY_DOWN, 0},         {"DOWN", KEY_UP, 0},
    {"LEFT", KEY_LEFT, 0},       {"RIGHT", KEY_RIGHT, 0},
    {"F1", KEY_MOVE, KEY_MOVE_LONG}, {"F2", KEY_F2, KEY_F2_LONG},
    {"F3", KEY_F3, KEY_F3_LONG}, {"F4", KEY_F4, KEY_F4_LONG},
    {"AUTO", KEY_AUTO, KEY_AUTO_LONG}, {"SAVE", KEY_SAVE, KEY_SAVE_LONG},
    {"CH1", KEY_CH1, KEY_CH1_LONG}, {"CH2", KEY_CH2, 0},
};

static void put_status(ui_remote_status_t st) {
    static const char *const text[] = {
        "OK", "ERR out of range", "ERR not available now", "ERR busy (Bode sweep running)",
        "ERR storage (drive busy or full)",
    };
    put_line(text[st <= UI_REMOTE_E_STORAGE ? st : UI_REMOTE_E_STATE]);
}

// ---------------------------------------------------------------------------
// binary blocks: "#<n><length>" followed by raw bytes and "\n" (SCPI style)
// ---------------------------------------------------------------------------

typedef uint8_t (*block_reader_t)(uint32_t offset, uint8_t *dst, uint16_t len);

static void send_block(uint32_t size, block_reader_t reader) {
    uint8_t chunk[REMOTE_CHUNK];
    char digits[11];
    char header[3] = {'#', 0, 0};
    uint8_t n = sizeof(digits) - 1u;
    uint32_t v = size;

    digits[n] = 0;
    do {
        digits[--n] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    header[1] = (char)('0' + (sizeof(digits) - 1u - n));
    put(header);
    put(digits + n);

    for (uint32_t off = 0; off < size && !out_failed; off += REMOTE_CHUNK) {
        uint16_t len = (uint16_t)(size - off < REMOTE_CHUNK ? size - off : REMOTE_CHUNK);
        if (!reader(off, chunk, len)) {
            for (uint16_t i = 0; i < len; ++i) {
                chunk[i] = 0;   // the length is already promised; keep the framing intact
            }
        }
        emit(chunk, len);
    }
    put("\n");
}

static uint8_t wave_reader(uint32_t offset, uint8_t *dst, uint16_t len) {
    return ui_remote_wave_read(offset, dst, len);
}

static uint8_t bode_reader(uint32_t offset, uint8_t *dst, uint16_t len) {
    return ui_remote_bode_read(offset, dst, len);
}

// ---------------------------------------------------------------------------
// command handlers
// ---------------------------------------------------------------------------

typedef struct remote_cmd remote_cmd_t;
struct remote_cmd {
    const char *name;
    void (*run)(const remote_cmd_t *cmd, char *arg);
    uint8_t param;
};

static void cmd_idn(const remote_cmd_t *c, char *arg) {
    (void)c;
    (void)arg;
    put("OpenScope,F2C23T,");
    put(ui_remote_hw());
    put(",");
    put_line(ui_remote_version());
}

static void cmd_help(const remote_cmd_t *c, char *arg) {
    (void)c;
    (void)arg;
    put_line("*IDN?  HELP  SYS?  SCREEN? | SCREEN DMM|SCOPE|GEN|MENU|SETTINGS");
    put_line("MEAS?  MEAS:ALL?  MEAS:RAW?  MEAS:MODE? | MEAS:MODE AUTO|DCV|ACV|RES|DIODE|CAP|LIVE|TEMP|AC10A|DC10A|ACMA|DCMA");
    put_line("MEAS:STAT?  MEAS:STAT:RESET  MEAS:HOLD|MEAS:REL|MEAS:LOCK ON|OFF  MEAS:STREAM ON|OFF");
    put_line("MEAS:TOL <%>|OFF  MEAS:TOL?  MEAS:ESERIES?  MEAS:BREAKS?");
    put_line("LOG?  LOG:START [seconds]  LOG:STOP (saves LOG_nn.CSV)");
    put_line("GEN?  GEN:WAVE <name>  GEN:FREQ <hz|1k|2M>  GEN:DUTY <%>  GEN:AMP <volts>  GEN:OUT ON|OFF");
    put_line("ARB:LOAD <n>  ARB:DATA <hex>  ARB:END  ARB:SAVE  ARB?");
    put_line("SCOPE:RUN  SCOPE:STOP  SCOPE:RUN?  WAVE? (CSV block)  BODE? (CSV block)");
    put_line("SCREENSHOT? (BMP block)  SCREENSHOT:RLE? (compressed block)");
    put_line("KEY <MENU|OK|UP|DOWN|LEFT|RIGHT|F1..F4|AUTO|SAVE|CH1|CH2> [LONG]");
    put_line("BOOTLOADER CONFIRM (reboot into the USB upgrade mode)");
    put_line("OK");
}

static void cmd_screen_query(const remote_cmd_t *c, char *arg) {
    (void)c;
    (void)arg;
    put_line(name_or(screen_names, UI_REMOTE_SCREEN_COUNT, ui_remote_screen()));
}

static void cmd_screen(const remote_cmd_t *c, char *arg) {
    int8_t idx = find_name(screen_names, UI_REMOTE_SCREEN_COUNT, arg);
    (void)c;
    if (idx < 0) {
        put_line("ERR unknown screen");
        return;
    }
    ui_remote_set_screen((uint8_t)idx);
    put_line("OK");
}

// MEAS?  "<value>[ <unit>] <MODE>[ HOLD][ REL][ LOCK]" or "NONE"
static void cmd_meas(const remote_cmd_t *c, char *arg) {
    ui_remote_meter_t m;
    (void)c;
    (void)arg;
    ui_remote_meter(&m);
    if (!m.valid) {
        put_line("NONE");
        return;
    }
    put(m.value);
    if (m.numeric && m.unit[0]) {
        put(" ");
        put(m.unit);
    }
    put(" ");
    put(name_or(meter_names, DMM_MODE_COUNT, m.mode));
    put(m.hold ? " HOLD" : "");
    put(m.rel ? " REL" : "");
    put(m.range_locked ? " LOCK" : "");
    put("\n");
}

// MEAS:RAW?  live chip reading "<value>[ <unit>]" or "NONE"
static void cmd_meas_raw(const remote_cmd_t *c, char *arg) {
    ui_remote_meter_t m;
    (void)c;
    (void)arg;
    ui_remote_meter(&m);
    if (!m.raw[0]) {
        put_line("NONE");
        return;
    }
    put(m.raw);
    if (m.raw_unit[0]) {
        put(" ");
        put(m.raw_unit);
    }
    put("\n");
}

// MEAS:ALL?  value;unit;mode;flags;min;avg;max;statunit;count;DMM|OTHER
// flags: H hold, R relative, L range lock, W >= 30 V, D dangerous voltage
static void put_meas_all(void) {
    ui_remote_meter_t m;
    ui_remote_stats_t st;
    ui_remote_meter(&m);
    ui_remote_stats(&st);
    put(m.valid ? m.value : "");
    put(";");
    put(m.valid && m.numeric ? m.unit : "");
    put(";");
    put(name_or(meter_names, DMM_MODE_COUNT, m.mode));
    put(";");
    put(m.hold ? "H" : "");
    put(m.rel ? "R" : "");
    put(m.range_locked ? "L" : "");
    put(m.hazard == 1u ? "W" : (m.hazard >= 2u ? "D" : ""));
    put(";");
    if (st.valid) {
        put(st.min);
        put(";");
        put(st.avg);
        put(";");
        put(st.max);
        put(";");
        put(st.unit);
        put(";");
        put_u32(st.count);
    } else {
        put(";;;;0");
    }
    put(";");
    put(ui_remote_screen() == UI_REMOTE_DMM ? "DMM" : "OTHER");
    put("\n");
}

static void cmd_meas_all(const remote_cmd_t *c, char *arg) {
    (void)c;
    (void)arg;
    put_meas_all();
}

// MEAS:STREAM ON|OFF: after "OK", every new reading arrives as "=" followed by
// the MEAS:ALL? fields. Closing the port turns the stream off.
static void cmd_meas_stream(const remote_cmd_t *c, char *arg) {
    uint8_t on;
    (void)c;
    if (!parse_on_off(arg, &on)) {
        put_line("ERR expected ON or OFF");
        return;
    }
    stream_on = on;
    stream_seq = ui_remote_meter_seq();
    put_line("OK");
}

static void cmd_meas_stream_query(const remote_cmd_t *c, char *arg) {
    (void)c;
    (void)arg;
    put_line(stream_on ? "1" : "0");
}

uint8_t remote_stream_poll(remote_out_fn_t out) {
    uint16_t seq = ui_remote_meter_seq();
    if (!stream_on || seq == stream_seq) {
        return 0;
    }
    stream_seq = seq;
    out_fn = out;
    out_failed = 0;
    put("=");
    put_meas_all();
    return 1;
}

void remote_stream_stop(void) {
    stream_on = 0;
}

static void cmd_meas_mode_query(const remote_cmd_t *c, char *arg) {
    ui_remote_meter_t m;
    (void)c;
    (void)arg;
    ui_remote_meter(&m);
    put_line(name_or(meter_names, DMM_MODE_COUNT, m.mode));
}

static void cmd_meas_mode(const remote_cmd_t *c, char *arg) {
    int8_t idx = find_name(meter_names, DMM_MODE_COUNT, arg);
    (void)c;
    if (idx < 0 || idx == DMM_MODE_CONT) {   // continuity lives inside DIODE
        put_line("ERR unknown mode");
        return;
    }
    put_status(ui_remote_set_meter_mode((uint8_t)idx));
}

static void cmd_meas_flag(const remote_cmd_t *c, char *arg) {
    uint8_t on;
    if (!parse_on_off(arg, &on)) {
        put_line("ERR expected ON or OFF");
        return;
    }
    put_status(ui_remote_meter_flag(c->param, on));
}

// MEAS:STAT?  "<min> <avg> <max> <unit> <count>" or "NONE"
static void cmd_stats(const remote_cmd_t *c, char *arg) {
    ui_remote_stats_t st;
    (void)c;
    (void)arg;
    ui_remote_stats(&st);
    if (!st.valid) {
        put_line("NONE");
        return;
    }
    put(st.min);
    put(" ");
    put(st.avg);
    put(" ");
    put(st.max);
    put(" ");
    put(st.unit);
    put(" ");
    put_u32(st.count);
    put("\n");
}

static void cmd_stats_reset(const remote_cmd_t *c, char *arg) {
    (void)c;
    (void)arg;
    ui_remote_stats_reset();
    put_line("OK");
}

// MEAS:TOL <0.5|1|2|5|10|20>[%] | OFF: sorting tolerance around the REL reference.
static void cmd_meas_tol(const remote_cmd_t *c, char *arg) {
    uint32_t tenths = 0;
    (void)c;
    if (!str_eq(arg, "OFF") && !remote_parse_number(arg, 1, "%", &tenths)) {
        put_line("ERR bad number");
        return;
    }
    put_status(ui_remote_set_tolerance((uint16_t)(tenths > 0xFFFFu ? 0xFFFFu : tenths)));
}

// MEAS:TOL?  "TOL=<5%|OFF> DEV=<+1.23%|-> SORT=PASS|LOW|HIGH|NONE"
static void cmd_meas_tol_query(const remote_cmd_t *c, char *arg) {
    static const char *const sort_names[] = {"NONE", "PASS", "LOW", "HIGH"};
    ui_remote_tools_t t;
    (void)c;
    (void)arg;
    ui_remote_tools(&t);
    put("TOL=");
    put(t.tol);
    put(" DEV=");
    put(t.dev_valid ? t.dev : "-");
    put(" SORT=");
    put_line(sort_names[t.sort & 3u]);
}

// MEAS:ESERIES?  "E24=4.7k E96=4.64k" for a resistance reading, else "NONE"
static void cmd_meas_eseries(const remote_cmd_t *c, char *arg) {
    ui_remote_tools_t t;
    (void)c;
    (void)arg;
    ui_remote_tools(&t);
    if (!t.eseries_valid) {
        put_line("NONE");
        return;
    }
    put("E24=");
    put(t.e24);
    put(" E96=");
    put_line(t.e96);
}

// MEAS:BREAKS?  short -> open changes in the continuity test since CH2 /
// MEAS:STAT:RESET, "NONE" before the first short.
static void cmd_meas_breaks(const remote_cmd_t *c, char *arg) {
    ui_remote_tools_t t;
    (void)c;
    (void)arg;
    ui_remote_tools(&t);
    if (!t.breaks_armed) {
        put_line("NONE");
        return;
    }
    put_u32(t.breaks);
    put("\n");
}

// ARB:LOAD <n>, then ARB:DATA <hex> lines of up to 40 samples (two hex digits
// each, 0..255), then ARB:END: the generator plays the uploaded waveform.
static void cmd_arb_load(const remote_cmd_t *c, char *arg) {
    uint32_t n;
    (void)c;
    if (!remote_parse_number(arg, 0, 0, &n)) {
        put_line("ERR bad number");
        return;
    }
    put_status(ui_remote_arb_begin((uint16_t)(n > 0xFFFFu ? 0xFFFFu : n)));
}

static int8_t hex_digit(char ch) {
    if (ch >= '0' && ch <= '9') {
        return (int8_t)(ch - '0');
    }
    ch = upper(ch);
    if (ch >= 'A' && ch <= 'F') {
        return (int8_t)(ch - 'A' + 10);
    }
    return -1;
}

static void cmd_arb_data(const remote_cmd_t *c, char *arg) {
    enum { ARB_DATA_MAX = 40 };
    uint8_t samples[ARB_DATA_MAX];
    uint8_t n = 0;
    (void)c;
    while (arg[0] && arg[0] != ' ') {
        int8_t hi = hex_digit(arg[0]);
        int8_t lo = arg[1] ? hex_digit(arg[1]) : -1;
        if (hi < 0 || lo < 0 || n >= ARB_DATA_MAX) {
            put_line("ERR bad number");
            return;
        }
        samples[n++] = (uint8_t)((hi << 4) | lo);
        arg += 2;
    }
    if (!n) {
        put_line("ERR bad number");
        return;
    }
    put_status(ui_remote_arb_data(samples, n));
}

static void cmd_arb_end(const remote_cmd_t *c, char *arg) {
    (void)c;
    (void)arg;
    put_status(ui_remote_arb_end());
}

// ARB:SAVE  "OK ARB_nn.CSV": the loaded waveform as a file on the drive.
static void cmd_arb_save(const remote_cmd_t *c, char *arg) {
    uint8_t index = 0;
    ui_remote_status_t st;
    char name[] = "OK ARB_00.CSV";
    (void)c;
    (void)arg;
    st = ui_remote_arb_save(&index);
    if (st != UI_REMOTE_OK) {
        put_status(st);
        return;
    }
    name[7] = (char)('0' + (index / 10u) % 10u);
    name[8] = (char)('0' + index % 10u);
    put_line(name);
}

// ARB?  "N=<samples> SRC=USB|FILE|NONE"
static void cmd_arb_query(const remote_cmd_t *c, char *arg) {
    ui_remote_arb_t a;
    (void)c;
    (void)arg;
    ui_remote_arb(&a);
    put("N=");
    put_u32(a.count);
    put(" SRC=");
    put_line(!a.count ? "NONE" : (a.from_usb ? "USB" : "FILE"));
}

// GEN?  "WAVE=<w> FREQ=<hz> DUTY=<%> AMP=<v.v> OUT=ON|OFF SWEEP=<n> FM=<n>"
static void cmd_gen_query(const remote_cmd_t *c, char *arg) {
    ui_remote_gen_t g;
    (void)c;
    (void)arg;
    ui_remote_gen(&g);
    put("WAVE=");
    put(name_or(wave_names, SIGGEN_WAVE_COUNT, g.wave));
    put(" FREQ=");
    put_u32(g.freq_hz);
    put(" DUTY=");
    put_u32(g.duty_percent);
    put(" AMP=");
    put_tenths(g.amp_tenths_v);
    put(" OUT=");
    put(g.output_on ? "ON" : "OFF");
    put(" SWEEP=");
    put_u32(g.sweep_mode);
    put(" FM=");
    put_u32(g.fm_mode);
    put("\n");
}

static void cmd_gen_set(const remote_cmd_t *c, char *arg) {
    ui_remote_gen_t g;
    uint32_t v;

    ui_remote_gen(&g);
    switch (c->param) {
    case UI_REMOTE_GEN_WAVE: {
        int8_t idx = find_name(wave_names, SIGGEN_WAVE_COUNT, arg);
        if (idx < 0) {
            put_line("ERR unknown wave");
            return;
        }
        g.wave = (uint8_t)idx;
        break;
    }
    case UI_REMOTE_GEN_FREQ:
        if (!remote_parse_number(arg, 0, "HZ", &v)) {
            put_line("ERR bad number");
            return;
        }
        g.freq_hz = v;
        break;
    case UI_REMOTE_GEN_DUTY:
        if (!remote_parse_number(arg, 0, "%", &v)) {
            put_line("ERR bad number");
            return;
        }
        g.duty_percent = (uint8_t)(v > 255u ? 255u : v);
        break;
    case UI_REMOTE_GEN_AMP:
        if (!remote_parse_number(arg, 1, "V", &v)) {
            put_line("ERR bad number");
            return;
        }
        g.amp_tenths_v = (uint8_t)(v > 255u ? 255u : v);
        break;
    default:
        if (!parse_on_off(arg, &g.output_on)) {
            put_line("ERR expected ON or OFF");
            return;
        }
        break;
    }
    put_status(ui_remote_set_gen(&g, c->param));
}

static void cmd_scope_run(const remote_cmd_t *c, char *arg) {
    (void)arg;
    put_status(ui_remote_scope_run(c->param));
}

static void cmd_scope_run_query(const remote_cmd_t *c, char *arg) {
    (void)c;
    (void)arg;
    put_line(ui_remote_scope_running() ? "1" : "0");
}

// SYS?  "LOAD=<%> PEAK=<%> RENDER=<ms> FRAME=<ms> BATT=<mV> PCT=<%> CHG=0|1"
static void cmd_sys(const remote_cmd_t *c, char *arg) {
    ui_remote_system_t st;
    (void)c;
    (void)arg;
    ui_remote_system(&st);
    put("LOAD=");
    put_u32(st.load_pct);
    put(" PEAK=");
    put_u32(st.load_peak_pct);
    put(" RENDER=");
    put_tenths(st.render_ms_x10);
    put(" FRAME=");
    put_tenths(st.frame_ms_x10);
    put(" BATT=");
    put_u32(st.battery_mv);
    put(" PCT=");
    put_u32(st.battery_pct);
    put(st.charging ? " CHG=1\n" : " CHG=0\n");
}

static void cmd_wave(const remote_cmd_t *c, char *arg) {
    uint32_t size;
    (void)c;
    (void)arg;
    if (!ui_remote_wave_begin(&size)) {
        put_line("ERR no captured frame (open the scope screen)");
        return;
    }
    send_block(size, wave_reader);
}

static void cmd_screenshot(const remote_cmd_t *c, char *arg) {
    (void)c;
    (void)arg;
    send_block(SCREENSHOT_FILE_SIZE, screenshot_render_current);
}

// SCREENSHOT:RLE?  run-length coded RGB565 (screenshot.h), typically 10-30 KB
static void cmd_screenshot_rle(const remote_cmd_t *c, char *arg) {
    (void)c;
    (void)arg;
    send_block(screenshot_rle_size(), screenshot_rle_render);
}

static void cmd_bode(const remote_cmd_t *c, char *arg) {
    uint32_t size;
    (void)c;
    (void)arg;
    if (!ui_remote_bode_begin(&size)) {
        put_line("ERR no Bode results (run a sweep: scope, CH1 long, BODE PLOT)");
        return;
    }
    send_block(size, bode_reader);
}

// LOG?  "REC=0|1 INT=<s> N=<samples> FILES=<n>"
static void cmd_log_query(const remote_cmd_t *c, char *arg) {
    ui_remote_log_t lg;
    (void)c;
    (void)arg;
    ui_remote_log(&lg);
    put(lg.active ? "REC=1 INT=" : "REC=0 INT=");
    put_u32(lg.interval_s);
    put(" N=");
    put_u32(lg.samples);
    put(" FILES=");
    put_u32(lg.files);
    put("\n");
}

// LOG:START [seconds]  (default 1)
static void cmd_log_start(const remote_cmd_t *c, char *arg) {
    uint32_t v = 1;
    (void)c;
    if (*arg && !remote_parse_number(arg, 0, "S", &v)) {
        put_line("ERR bad number");
        return;
    }
    put_status(ui_remote_log_start((uint16_t)(v > 0xFFFFu ? 0xFFFFu : v)));
}

static void cmd_log_stop(const remote_cmd_t *c, char *arg) {
    (void)c;
    (void)arg;
    put_status(ui_remote_log_stop());
}

static void cmd_key(const remote_cmd_t *c, char *arg) {
    char *mod = split_arg(arg);
    uint8_t is_long = (uint8_t)(*mod && str_eq(mod, "LONG"));
    (void)c;
    if (*mod && !is_long) {
        put_line("ERR expected LONG");
        return;
    }
    for (uint8_t i = 0; i < (uint8_t)(sizeof(keys) / sizeof(keys[0])); ++i) {
        if (str_eq(keys[i].name, arg)) {
            uint32_t ev = is_long ? keys[i].key_long : keys[i].key;
            if (!ev) {
                put_line("ERR no long press for this key");
                return;
            }
            ui_handle_keys(ev);
            put_line("OK");
            return;
        }
    }
    put_line("ERR unknown key");
}

#ifndef REMOTE_HOST_TEST
static void remote_enter_bootloader(void) {
    ui_note_runtime_settings();
    settings_flush();
    (void)usb_cdc_flush();
    delay_ms(30);
    usb_msc_set_enabled(0);   // clean USB disconnect before the hand-over
    delay_ms(200);            // long enough for the host to register the detach
    fw_enter_bootloader();
}
#endif

static void cmd_bootloader(const remote_cmd_t *c, char *arg) {
    (void)c;
    if (!HW_TARGET_HW40) {
        // Only the HW4.0 bootloader is known to stay in upgrade mode once the
        // app start is erased; elsewhere this could brick the meter.
        put_line("ERR not supported on this hardware");
        return;
    }
    if (!str_eq(arg, "CONFIRM")) {
        put_line("ERR this erases the app start; send: BOOTLOADER CONFIRM");
        return;
    }
    put_line("OK entering bootloader");
    remote_enter_bootloader();
}

static const remote_cmd_t commands[] = {
    {"*IDN?", cmd_idn, 0},
    {"HELP", cmd_help, 0},
    {"?", cmd_help, 0},
    {"SYS?", cmd_sys, 0},
    {"SCREEN?", cmd_screen_query, 0},
    {"SCREEN", cmd_screen, 0},
    {"MEAS?", cmd_meas, 0},
    {"MEAS:ALL?", cmd_meas_all, 0},
    {"MEAS:RAW?", cmd_meas_raw, 0},
    {"MEAS:STREAM", cmd_meas_stream, 0},
    {"MEAS:STREAM?", cmd_meas_stream_query, 0},
    {"MEAS:MODE?", cmd_meas_mode_query, 0},
    {"MEAS:MODE", cmd_meas_mode, 0},
    {"MEAS:HOLD", cmd_meas_flag, UI_REMOTE_FLAG_HOLD},
    {"MEAS:REL", cmd_meas_flag, UI_REMOTE_FLAG_REL},
    {"MEAS:LOCK", cmd_meas_flag, UI_REMOTE_FLAG_LOCK},
    {"MEAS:STAT?", cmd_stats, 0},
    {"MEAS:STAT:RESET", cmd_stats_reset, 0},
    {"MEAS:TOL", cmd_meas_tol, 0},
    {"MEAS:TOL?", cmd_meas_tol_query, 0},
    {"MEAS:ESERIES?", cmd_meas_eseries, 0},
    {"MEAS:BREAKS?", cmd_meas_breaks, 0},
    {"GEN?", cmd_gen_query, 0},
    {"GEN:WAVE", cmd_gen_set, UI_REMOTE_GEN_WAVE},
    {"GEN:FREQ", cmd_gen_set, UI_REMOTE_GEN_FREQ},
    {"GEN:DUTY", cmd_gen_set, UI_REMOTE_GEN_DUTY},
    {"GEN:AMP", cmd_gen_set, UI_REMOTE_GEN_AMP},
    {"GEN:OUT", cmd_gen_set, UI_REMOTE_GEN_OUTPUT},
    {"ARB:LOAD", cmd_arb_load, 0},
    {"ARB:DATA", cmd_arb_data, 0},
    {"ARB:END", cmd_arb_end, 0},
    {"ARB:SAVE", cmd_arb_save, 0},
    {"ARB?", cmd_arb_query, 0},
    {"SCOPE:RUN", cmd_scope_run, 1},
    {"SCOPE:STOP", cmd_scope_run, 0},
    {"SCOPE:RUN?", cmd_scope_run_query, 0},
    {"WAVE?", cmd_wave, 0},
    {"SCREENSHOT?", cmd_screenshot, 0},
    {"SCREENSHOT:RLE?", cmd_screenshot_rle, 0},
    {"BODE?", cmd_bode, 0},
    {"LOG?", cmd_log_query, 0},
    {"LOG:START", cmd_log_start, 0},
    {"LOG:STOP", cmd_log_stop, 0},
    {"KEY", cmd_key, 0},
    {"BOOTLOADER", cmd_bootloader, 0},
};

void remote_execute(char *line, remote_out_fn_t out) {
    char *cmd = skip_spaces(line);
    char *arg;

    out_fn = out;
    out_failed = 0;
    if (!*cmd) {
        return;
    }
    arg = split_arg(cmd);
    for (uint8_t i = 0; i < (uint8_t)(sizeof(commands) / sizeof(commands[0])); ++i) {
        if (str_eq(commands[i].name, cmd)) {
            commands[i].run(&commands[i], arg);
            return;
        }
    }
    put_line("ERR unknown command, try HELP");
}

// ---------------------------------------------------------------------------
// line assembly
// ---------------------------------------------------------------------------

uint16_t remote_feed(remote_line_t *st, const uint8_t *data, uint16_t len, remote_out_fn_t out) {
    uint16_t lines = 0;
    for (uint16_t i = 0; i < len; ++i) {
        char c = (char)data[i];
        if (c == '\n' || c == '\r') {
            if (st->overflow) {
                out_fn = out;
                out_failed = 0;
                put_line("ERR line too long");
                ++lines;
            } else if (st->len) {
                st->buf[st->len] = 0;
                remote_execute(st->buf, out);
                ++lines;
            }
            st->len = 0;
            st->overflow = 0;
        } else if (st->len < REMOTE_LINE_MAX - 1u) {
            st->buf[st->len++] = c;
        } else {
            st->overflow = 1;
        }
    }
    return lines;
}

void remote_reset(remote_line_t *st) {
    st->len = 0;
    st->overflow = 0;
}

#ifndef REMOTE_HOST_TEST
static remote_line_t usb_line;

static uint8_t usb_out(const uint8_t *data, uint16_t len) {
    return usb_cdc_write(data, len);
}

void remote_poll(void) {
    uint8_t buf[32];
    uint16_t n;
    uint16_t lines = 0;

    if (!usb_cdc_connected()) {
        remote_reset(&usb_line);
        remote_stream_stop();
        return;
    }
    while (lines < REMOTE_LINES_PER_POLL && (n = usb_cdc_read(buf, sizeof(buf))) != 0u) {
        uint16_t done = remote_feed(&usb_line, buf, n, usb_out);
        if (done) {
            ui_remote_activity();
        }
        lines = (uint16_t)(lines + done);
    }
    (void)remote_stream_poll(usb_out);
}
#endif
