#include "remote.h"

#include "board.h"
#include "fw_update.h"
#include "settings.h"
#include "screenshot.h"
#include "siggen.h"
#include "ui.h"
#include "usb_msc.h"

#include <stdint.h>

enum {
    REMOTE_LINE_MAX = 96,
    REMOTE_CHUNK = 256,
};

static char line_buf[REMOTE_LINE_MAX];
static uint8_t line_len;
static uint8_t line_overflow;
static remote_out_fn_t out_fn;
static uint8_t parse_on_off(const char *arg, uint8_t *out);

// ---------------------------------------------------------------------------
// small text helpers
// ---------------------------------------------------------------------------

static char upper(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

static uint8_t str_len(const char *s) {
    uint8_t n = 0;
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

static void put(const char *s) {
    out_fn((const uint8_t *)s, str_len(s));
}

static void put_line(const char *s) {
    put(s);
    put("\n");
}

static void put_u32(uint32_t v) {
    char tmp[11];
    char out[11];
    uint8_t n = 0;
    do {
        tmp[n++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    for (uint8_t i = 0; i < n; ++i) {
        out[i] = tmp[n - 1u - i];
    }
    out[n] = 0;
    put(out);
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

// Parses "1234", "2.5", "1k", "1.5M" into value * 10^scale_digits (rounded).
static uint8_t parse_number(const char *s, uint8_t scale_digits, uint32_t *out) {
    uint32_t whole = 0;
    uint32_t frac = 0;
    uint8_t frac_digits = 0;
    uint8_t digits = 0;
    uint32_t mult = 1;

    while (*s >= '0' && *s <= '9') {
        if (whole > 400000000u) {
            return 0;
        }
        whole = whole * 10u + (uint32_t)(*s++ - '0');
        ++digits;
    }
    if (*s == '.' || *s == ',') {
        ++s;
        while (*s >= '0' && *s <= '9') {
            if (frac_digits < 6u) {
                frac = frac * 10u + (uint32_t)(*s - '0');
                ++frac_digits;
            }
            ++s;
            ++digits;
        }
    }
    if (!digits) {
        return 0;
    }
    if (upper(*s) == 'K') {
        mult = 1000u;
        ++s;
    } else if (*s == 'M') {
        mult = 1000000u;
        ++s;
    }
    while (upper(*s) == 'H' || upper(*s) == 'Z' || upper(*s) == 'V' || *s == '%') {
        ++s;   // tolerate unit suffixes: Hz, V, %
    }
    if (*skip_spaces((char *)s)) {
        return 0;
    }
    // value = (whole + frac / 10^frac_digits) * mult * 10^scale_digits
    {
        uint32_t scale = 1;
        for (uint8_t i = 0; i < scale_digits; ++i) {
            scale *= 10u;
        }
        uint64_t total = (uint64_t)whole * mult * scale;
        uint64_t f = (uint64_t)frac * mult * scale;
        uint32_t div = 1;
        for (uint8_t i = 0; i < frac_digits; ++i) {
            div *= 10u;
        }
        // 64-bit by 32-bit division is avoided: frac*mult*scale stays well below 2^32 here
        if (f > 0xFFFFFFFFull) {
            return 0;
        }
        total += ((uint32_t)f + div / 2u) / div;
        if (total > 0xFFFFFFFFull) {
            return 0;
        }
        *out = (uint32_t)total;
    }
    return 1;
}

// ---------------------------------------------------------------------------
// name tables
// ---------------------------------------------------------------------------

static const char *const screen_names[] = {"DMM", "SCOPE", "GEN", "MENU", "SETTINGS"};
static const char *const meter_names[13] = {
    "AUTO", "DCV", "ACV", "RES", "DIODE", "CAP", "LIVE", "CONT", "TEMP", "AC10A", "DC10A", "ACMA", "DCMA",
};
static const char *const wave_names[SIGGEN_WAVE_COUNT] = {
    "SINE", "SQUARE", "SAW", "HALF", "FULL", "STEPUP", "STEPDN", "EXPUP", "EXPDN", "DC",
    "MULTI", "SINK", "LORENTZ", "TRI", "NOISE", "ARB",
};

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

static int8_t find_name(const char *const *table, uint8_t count, const char *name) {
    for (uint8_t i = 0; i < count; ++i) {
        if (str_eq(table[i], name)) {
            return (int8_t)i;
        }
    }
    return -1;
}

// ---------------------------------------------------------------------------
// binary blocks: "#<n><length>" followed by raw bytes and "\n" (SCPI style)
// ---------------------------------------------------------------------------

typedef uint8_t (*block_reader_t)(uint32_t offset, uint8_t *dst, uint16_t len);

static void send_block(uint32_t size, block_reader_t reader) {
    uint8_t chunk[REMOTE_CHUNK];
    char header[14];
    char digits[11];
    uint8_t n = 0;
    uint32_t v = size;

    do {
        digits[n++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    header[0] = '#';
    header[1] = (char)('0' + n);
    for (uint8_t i = 0; i < n; ++i) {
        header[2u + i] = digits[n - 1u - i];
    }
    header[2u + n] = 0;
    put(header);
    for (uint32_t off = 0; off < size; off += REMOTE_CHUNK) {
        uint16_t len = (uint16_t)(size - off < REMOTE_CHUNK ? size - off : REMOTE_CHUNK);
        if (!reader(off, chunk, len)) {
            for (uint16_t i = 0; i < len; ++i) {
                chunk[i] = 0;
            }
        }
        out_fn(chunk, len);
    }
    put("\n");
}

// ---------------------------------------------------------------------------
// commands
// ---------------------------------------------------------------------------

static void cmd_help(void) {
    put_line("*IDN?  HELP  SCREEN? | SCREEN DMM|SCOPE|GEN|MENU|SETTINGS");
    put_line("MEAS?  MEAS:MODE? | MEAS:MODE AUTO|DCV|ACV|RES|DIODE|CAP|LIVE|TEMP|AC10A|DC10A|ACMA|DCMA");
    put_line("MEAS:STAT?  MEAS:STAT:RESET  MEAS:ALL?  MEAS:HOLD|MEAS:REL|MEAS:LOCK ON|OFF");
    put_line("GEN?  GEN:WAVE <name>  GEN:FREQ <hz|1k|2M>  GEN:DUTY <%>  GEN:AMP <volts>  GEN:OUT ON|OFF");
    put_line("SCOPE:RUN  SCOPE:STOP  SCOPE:RUN?  WAVE? (CSV block)  SCREENSHOT? (BMP block)");
    put_line("KEY <MENU|OK|UP|DOWN|LEFT|RIGHT|F1..F4|AUTO|SAVE|CH1|CH2> [LONG]");
    put_line("BOOTLOADER CONFIRM (reboot into the USB upgrade mode)");
    put_line("OK");
}

static void cmd_meas(void) {
    ui_remote_meter_t m;
    ui_remote_meter(&m);
    if (!m.valid) {
        put_line("NONE");
        return;
    }
    put(m.value);
    if (m.unit[0]) {
        put(" ");
        put(m.unit);
    }
    put(" ");
    put(meter_names[m.mode < 13u ? m.mode : 0u]);
    if (m.hold) {
        put(" HOLD");
    }
    if (m.rel) {
        put(" REL");
    }
    if (m.range_locked) {
        put(" LOCK");
    }
    put("\n");
}

static void cmd_meas_all(void) {
    ui_remote_meter_t m;
    ui_remote_stats_t st;
    ui_remote_meter(&m);
    ui_remote_stats(&st);
    put(m.valid ? m.value : "");
    put(";");
    put(m.valid ? m.unit : "");
    put(";");
    put(meter_names[m.mode < 13u ? m.mode : 0u]);
    put(";");
    put(m.hold ? "H" : "");
    put(m.rel ? "R" : "");
    put(m.range_locked ? "L" : "");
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

static void cmd_meas_flag(uint8_t flag, const char *arg) {
    uint8_t on;
    if (!parse_on_off(arg, &on)) {
        put_line("ERR expected ON or OFF");
        return;
    }
    put_line(ui_remote_meter_flag(flag, on) ? "OK" : "ERR not available now");
}

static void cmd_stats(void) {
    ui_remote_stats_t st;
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

static void cmd_gen_query(void) {
    ui_remote_gen_t g;
    ui_remote_gen(&g);
    put("WAVE=");
    put(wave_names[g.wave < SIGGEN_WAVE_COUNT ? g.wave : 0u]);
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

static void cmd_gen_set(const char *what, const char *arg) {
    ui_remote_gen_t g;
    uint32_t v;
    uint8_t field = 0;

    ui_remote_gen(&g);
    if (str_eq(what, "GEN:WAVE")) {
        int8_t idx = find_name(wave_names, SIGGEN_WAVE_COUNT, arg);
        if (idx < 0) {
            put_line("ERR unknown wave");
            return;
        }
        g.wave = (uint8_t)idx;
        field = UI_REMOTE_GEN_WAVE;
    } else if (str_eq(what, "GEN:FREQ")) {
        if (!parse_number(arg, 0, &v)) {
            put_line("ERR bad number");
            return;
        }
        g.freq_hz = v;
        field = UI_REMOTE_GEN_FREQ;
    } else if (str_eq(what, "GEN:DUTY")) {
        if (!parse_number(arg, 0, &v) || v > 100u) {
            put_line("ERR bad number");
            return;
        }
        g.duty_percent = (uint8_t)v;
        field = UI_REMOTE_GEN_DUTY;
    } else if (str_eq(what, "GEN:AMP")) {
        if (!parse_number(arg, 1, &v) || v > 255u) {
            put_line("ERR bad number");
            return;
        }
        g.amp_tenths_v = (uint8_t)v;
        field = UI_REMOTE_GEN_AMP;
    } else if (str_eq(what, "GEN:OUT")) {
        if (!parse_on_off(arg, &g.output_on)) {
            put_line("ERR expected ON or OFF");
            return;
        }
        field = UI_REMOTE_GEN_OUTPUT;
    } else {
        put_line("ERR unknown command");
        return;
    }
    put_line(ui_remote_set_gen(&g, field) ? "OK" : "ERR out of range");
}

static void cmd_key(char *arg) {
    char *mod = split_arg(arg);
    uint8_t is_long = (uint8_t)(*mod && str_eq(mod, "LONG"));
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
    usb_msc_set_enabled(0);   // clean USB disconnect before the reset
    delay_ms(20);
    fw_enter_bootloader();
}
#endif

static uint8_t wave_reader(uint32_t offset, uint8_t *dst, uint16_t len) {
    return ui_remote_wave_read(offset, dst, len);
}

void remote_execute(char *line, remote_out_fn_t out) {
    char *cmd = skip_spaces(line);
    char *arg;
    out_fn = out;
    if (!*cmd) {
        return;
    }
    arg = split_arg(cmd);

    if (str_eq(cmd, "*IDN?")) {
        put("OpenScope,F2C23T,");
        put(ui_remote_hw());
        put(",");
        put_line(ui_remote_version());
    } else if (str_eq(cmd, "HELP") || str_eq(cmd, "?")) {
        cmd_help();
    } else if (str_eq(cmd, "SCREEN?")) {
        put_line(screen_names[ui_remote_screen() < 5u ? ui_remote_screen() : 0u]);
    } else if (str_eq(cmd, "SCREEN")) {
        int8_t idx = find_name(screen_names, 5, arg);
        if (idx < 0) {
            put_line("ERR unknown screen");
            return;
        }
        ui_remote_set_screen((uint8_t)idx);
        put_line("OK");
    } else if (str_eq(cmd, "MEAS?")) {
        cmd_meas();
    } else if (str_eq(cmd, "MEAS:MODE?")) {
        ui_remote_meter_t m;
        ui_remote_meter(&m);
        put_line(meter_names[m.mode < 13u ? m.mode : 0u]);
    } else if (str_eq(cmd, "MEAS:MODE")) {
        int8_t idx = find_name(meter_names, 13, arg);
        if (idx < 0 || idx == 7) {   // CONT is an alias handled by DIODE
            put_line("ERR unknown mode");
            return;
        }
        ui_remote_set_meter_mode((uint8_t)idx);
        put_line("OK");
    } else if (str_eq(cmd, "MEAS:ALL?")) {
        cmd_meas_all();
    } else if (str_eq(cmd, "MEAS:HOLD")) {
        cmd_meas_flag(UI_REMOTE_FLAG_HOLD, arg);
    } else if (str_eq(cmd, "MEAS:REL")) {
        cmd_meas_flag(UI_REMOTE_FLAG_REL, arg);
    } else if (str_eq(cmd, "MEAS:LOCK")) {
        cmd_meas_flag(UI_REMOTE_FLAG_LOCK, arg);
    } else if (str_eq(cmd, "MEAS:STAT?")) {
        cmd_stats();
    } else if (str_eq(cmd, "MEAS:STAT:RESET")) {
        ui_remote_stats_reset();
        put_line("OK");
    } else if (str_eq(cmd, "GEN?")) {
        cmd_gen_query();
    } else if (cmd[0] && upper(cmd[0]) == 'G' && upper(cmd[1]) == 'E' && upper(cmd[2]) == 'N' && cmd[3] == ':') {
        cmd_gen_set(cmd, arg);
    } else if (str_eq(cmd, "SCOPE:RUN")) {
        ui_remote_scope_run(1);
        put_line(ui_remote_screen() == UI_REMOTE_SCOPE ? "OK" : "ERR not on the scope screen");
    } else if (str_eq(cmd, "SCOPE:STOP")) {
        ui_remote_scope_run(0);
        put_line(ui_remote_screen() == UI_REMOTE_SCOPE ? "OK" : "ERR not on the scope screen");
    } else if (str_eq(cmd, "SCOPE:RUN?")) {
        put_line(ui_remote_scope_running() ? "1" : "0");
    } else if (str_eq(cmd, "WAVE?")) {
        uint32_t size;
        if (!ui_remote_wave_begin(&size)) {
            put_line("ERR no captured frame (open the scope screen)");
            return;
        }
        send_block(size, wave_reader);
    } else if (str_eq(cmd, "SCREENSHOT?")) {
        send_block(SCREENSHOT_FILE_SIZE, screenshot_render_current);
    } else if (str_eq(cmd, "KEY")) {
        cmd_key(arg);
    } else if (str_eq(cmd, "BOOTLOADER")) {
        if (!str_eq(arg, "CONFIRM")) {
            put_line("ERR this erases the app start; send: BOOTLOADER CONFIRM");
            return;
        }
        put_line("OK entering bootloader");
        remote_enter_bootloader();
    } else {
        put_line("ERR unknown command, try HELP");
    }
}

// ---------------------------------------------------------------------------

static void usb_out(const uint8_t *data, uint16_t len) {
    (void)usb_cdc_write(data, len);
}

void remote_poll(void) {
    uint8_t buf[32];
    uint16_t n;

    if (!usb_cdc_connected()) {
        line_len = 0;
        line_overflow = 0;
        return;
    }
    while ((n = usb_cdc_read(buf, sizeof(buf))) != 0u) {
        for (uint16_t i = 0; i < n; ++i) {
            char c = (char)buf[i];
            if (c == '\n' || c == '\r') {
                if (line_overflow) {
                    out_fn = usb_out;
                    put_line("ERR line too long");
                } else if (line_len) {
                    line_buf[line_len] = 0;
                    remote_execute(line_buf, usb_out);
                }
                line_len = 0;
                line_overflow = 0;
            } else if (line_len < REMOTE_LINE_MAX - 1u) {
                line_buf[line_len++] = c;
            } else {
                line_overflow = 1;
            }
        }
    }
}
