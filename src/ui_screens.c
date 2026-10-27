#include "ui_screens.h"

#include "text.h"

#include "dmm_tools.h"
#include "fw_update.h"
#include "i18n.h"
#include "meter.h"
#include "settings.h"
#include "siggen.h"
#include "theme.h"

#include <stdint.h>

enum {
    BODY_Y = TH_HEADER_H,
    PANEL_X = 6,
    PANEL_W = 308,
    PANEL_Y_WINDOWED = 30,
    PANEL_Y_IMMERSIVE = 22,
    PANEL_BOTTOM = 196,
};

// ---------------------------------------------------------------------------
// small helpers
// ---------------------------------------------------------------------------




static uint8_t text_is_numeric(const char *s) {
    uint8_t digits = 0;
    if (!s || !*s) {
        return 0;
    }
    while (*s) {
        if (*s >= '0' && *s <= '9') {
            ++digits;
        } else if (*s != '.' && *s != '-' && *s != '+' && *s != ' ') {
            return 0;
        }
        ++s;
    }
    return digits ? 1u : 0u;
}

// Split `text` at the space closest to its middle so both halves fit `w`.
static void wrap_two_lines(const char *text, const font_t *font, uint16_t w, char *l1, char *l2, uint8_t max) {
    uint8_t best = 0;
    uint8_t len = text_len(text);
    uint8_t mid = (uint8_t)(len / 2u);
    uint8_t best_dist = 255;

    if (lcd_utf8_width(font, text) <= w) {
        text_copy(l1, text, max);
        l2[0] = 0;
        return;
    }
    for (uint8_t i = 0; i < len; ++i) {
        if (text[i] == ' ') {
            uint8_t dist = i > mid ? (uint8_t)(i - mid) : (uint8_t)(mid - i);
            if (dist < best_dist) {
                best_dist = dist;
                best = i;
            }
        }
    }
    if (!best) {
        // No space to break at: hyphenate at the widest prefix that fits.
        uint8_t cut = 0;
        uint8_t count = 0;
        const char *p = text;
        uint16_t cell = font->width;
        uint16_t avail = w > cell ? (uint16_t)((w - cell) / cell) : 0u;   // keep room for '-'
        while (*p && count < avail) {
            (void)utf8_next(&p);
            ++count;
        }
        cut = (uint8_t)(p - text);
        if (!*p || cut == 0 || cut >= max - 2u) {
            text_copy(l1, text, max);
            l2[0] = 0;
            return;
        }
        for (uint8_t i = 0; i < cut; ++i) {
            l1[i] = text[i];
        }
        l1[cut] = '-';
        l1[cut + 1u] = 0;
        text_copy(l2, text + cut, max);
        return;
    }
    {
        uint8_t n = best < (uint8_t)(max - 1u) ? best : (uint8_t)(max - 1u);
        for (uint8_t i = 0; i < n; ++i) {
            l1[i] = text[i];
        }
        l1[n] = 0;
    }
    text_copy(l2, text + best + 1u, max);
}

uint16_t scr_mode_accent(uint8_t mode) {
    if (mode == SCR_MODE_SCOPE) {
        return TH_ACCENT_SCOPE;
    }
    if (mode == SCR_MODE_GEN) {
        return TH_ACCENT_GEN;
    }
    return TH_ACCENT_DMM;
}

const char *scr_mode_title(uint8_t mode) {
    if (mode == SCR_MODE_SCOPE) {
        return tr(STR_OSCILLOSCOPE);
    }
    if (mode == SCR_MODE_GEN) {
        return tr(STR_SIGNAL_GENERATOR);
    }
    return tr(STR_MULTIMETER);
}

static const char *mode_tag(uint8_t mode) {
    if (mode == SCR_MODE_SCOPE) {
        return tr(STR_TAB_SCOPE);
    }
    if (mode == SCR_MODE_GEN) {
        return tr(STR_TAB_GEN);
    }
    return tr(STR_TAB_DMM);
}

void scr_fill_background(void) {
    lcd_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, TH_BG);
}

// ---------------------------------------------------------------------------
// header / status bar
// ---------------------------------------------------------------------------

// Draws the status tags and battery, right-aligned, from x=right leftwards.
// Returns the leftmost x used.
static uint16_t draw_status_right(const scr_status_t *s, uint16_t y, uint16_t right, uint16_t bg) {
    uint16_t x = right;

    th_battery(x, (uint16_t)(y + 2u), s->battery_pct, s->charging, s->battery_low, s->blink_on, bg);
    x = (uint16_t)(x - 24u - 36u);

    if (s->rec_active) {
        x = (uint16_t)(x - th_tag_width("REC") - 3u);
        (void)th_tag(x, y, "REC", TH_RED, bg);
    }
    if (s->fft_kind == 3u) {
        x = (uint16_t)(x - th_tag_width("BOD") - 3u);
        (void)th_tag(x, y, "BOD", TH_CYAN, bg);
    } else if (s->fft_kind == 2u) {
        x = (uint16_t)(x - th_tag_width("X-Y") - 3u);
        (void)th_tag(x, y, "X-Y", TH_CYAN, bg);
    } else if (s->fft_kind == 1u) {
        x = (uint16_t)(x - th_tag_width("FFT") - 3u);
        (void)th_tag(x, y, "FFT", TH_CYAN, bg);
    }
    if (s->math_active) {
        x = (uint16_t)(x - th_tag_width("MATH") - 3u);
        (void)th_tag(x, y, "MATH", TH_CYAN, bg);
    }
    if (s->gen_active) {
        if (s->fm_active) {
            x = (uint16_t)(x - th_tag_width(tr(STR_CHIP_FM)) - 3u);
            (void)th_tag(x, y, tr(STR_CHIP_FM), TH_VIOLET, bg);
        }
        if (s->sweep_active) {
            x = (uint16_t)(x - th_tag_width(tr(STR_CHIP_SWEEP)) - 3u);
            (void)th_tag(x, y, tr(STR_CHIP_SWEEP), TH_VIOLET, bg);
        }
        x = (uint16_t)(x - th_tag_width(tr(STR_CHIP_GEN)) - 3u);
        (void)th_tag(x, y, tr(STR_CHIP_GEN), TH_VIOLET, bg);
    }
    return x;
}

// Title that shrinks to the small font when it would collide with the status area.
static void draw_title_fit(uint16_t x, uint16_t y, uint16_t right, const char *title, uint16_t color) {
    if (right > x && lcd_utf8_width(TH_FONT_BOLD, title) <= (uint16_t)(right - x)) {
        lcd_utf8_transparent(x, y, TH_FONT_BOLD, title, color);
    } else {
        lcd_utf8_transparent(x, (uint16_t)(y + 3u), TH_FONT_LABEL, title, color);
    }
}

void scr_header(const scr_status_t *status, const char *title, uint16_t accent) {
    uint16_t tag_w;
    uint16_t status_left;

    lcd_rect(0, 0, LCD_WIDTH, TH_HEADER_H, TH_BG_DEEP);
    lcd_rect(0, (uint16_t)(TH_HEADER_H - 1u), LCD_WIDTH, 1, TH_LINE);

    // mode tag, inverted
    tag_w = (uint16_t)(lcd_utf8_width(TH_FONT_LABEL, mode_tag(status->mode)) + 10u);
    lcd_rect(0, 0, tag_w, (uint16_t)(TH_HEADER_H - 1u), accent);
    lcd_utf8_align(0, 5, tag_w, TH_FONT_LABEL, mode_tag(status->mode), TH_BG_DEEP, accent, LCD_ALIGN_CENTER, 0);

    status_left = draw_status_right(status, 5, 316, TH_BG_DEEP);
    draw_title_fit((uint16_t)(tag_w + 8u), 3, (uint16_t)(status_left - 6u), title, TH_TEXT);
}

void scr_header_status_only(const scr_status_t *status) {
    lcd_rect(150, 0, 170, (uint16_t)(TH_HEADER_H - 1u), TH_BG_DEEP);
    (void)draw_status_right(status, 5, 316, TH_BG_DEEP);
}

void scr_micro_status(const scr_status_t *status, const char *title, uint16_t accent) {
    lcd_rect(0, 0, LCD_WIDTH, 20, TH_BG);
    lcd_rect(0, 3, 3, 14, accent);
    (void)draw_status_right(status, 3, 316, TH_BG);
    lcd_utf8_transparent(8, 3, TH_FONT_LABEL, title, TH_MUTED);
}

// ---------------------------------------------------------------------------
// multimeter
// ---------------------------------------------------------------------------

static const str_id_t dmm_mode_long[13] = {
    STR_DMM_AUTO, STR_DMM_DCV, STR_DMM_ACV, STR_DMM_RES, STR_DMM_DIODE, STR_DMM_CAP, STR_DMM_LIVE,
    STR_DMM_CONT, STR_DMM_TEMP, STR_DMM_AC_HI, STR_DMM_DC_HI, STR_DMM_AC_LO, STR_DMM_DC_LO,
};
static const str_id_t dmm_mode_short[13] = {
    STR_DMM_S_AUTO, STR_DMM_S_DCV, STR_DMM_S_ACV, STR_DMM_S_RES, STR_DMM_S_DIODE, STR_DMM_S_CAP,
    STR_DMM_S_LIVE, STR_DMM_S_CONT, STR_DMM_S_TEMP, STR_DMM_S_AC_HI, STR_DMM_S_DC_HI,
    STR_DMM_S_AC_LO, STR_DMM_S_DC_LO,
};

static uint8_t dmm_group_of(uint8_t mode) {
    if (mode >= 9u) {
        return 3;
    }
    if (mode == 6u || mode == 8u) {
        return 2;
    }
    if (mode == 4u || mode == 5u) {
        return 1;
    }
    if (mode == 0u) {
        return 0xFFu;   // auto: no group highlighted
    }
    return 0;
}

// Pretty unit text: KOHM -> kΩ, OHM -> Ω, UF -> µF, DEG -> °C, MA -> mA
static const char *pretty_unit(const char *unit, char *buf, uint8_t max) {
    if (!unit) {
        return "";
    }
    if ((unit[0] == 'K' || unit[0] == 'k') && unit[1] == 'O') {
        text_copy(buf, "kΩ", max);
        return buf;
    }
    if ((unit[0] == 'M') && unit[1] == 'O') {
        text_copy(buf, "MΩ", max);
        return buf;
    }
    if (unit[0] == 'O' && unit[1] == 'H') {
        text_copy(buf, "Ω", max);
        return buf;
    }
    if ((unit[0] == 'U' || unit[0] == 'u') && unit[1] == 'F') {
        text_copy(buf, "µF", max);
        return buf;
    }
    if ((unit[0] == 'N' || unit[0] == 'n') && unit[1] == 'F') {
        text_copy(buf, "nF", max);
        return buf;
    }
    if (unit[0] == 'M' && unit[1] == 'F') {
        text_copy(buf, "mF", max);
        return buf;
    }
    if (unit[0] == 'D' && unit[1] == 'E') {
        text_copy(buf, "°C", max);
        return buf;
    }
    if (unit[0] == 'M' && unit[1] == 'A' && !unit[2]) {
        text_copy(buf, "mA", max);
        return buf;
    }
    if (unit[0] == 'M' && unit[1] == 'V' && !unit[2]) {
        text_copy(buf, "mV", max);
        return buf;
    }
    return unit;
}

static uint16_t dmm_panel_y(const scr_dmm_view_t *v) {
    return v->chrome ? PANEL_Y_WINDOWED : PANEL_Y_IMMERSIVE;
}

static void dmm_draw_alert(const scr_dmm_view_t *v, uint16_t x, uint16_t y, uint16_t w) {
    const char *text;
    uint16_t color;
    uint16_t fg;

    if (v->alert == SCR_ALERT_NONE) {
        return;
    }
    if (v->alert == SCR_ALERT_LIVE_WIRE) {
        text = tr(STR_ALERT_LIVE_WIRE);
        color = TH_RED;
        fg = TH_TEXT;
    } else if (v->alert == SCR_ALERT_DANGER_V) {
        text = tr(STR_ALERT_DANGER_V);
        color = TH_RED;
        fg = TH_TEXT;
    } else if (v->alert == SCR_ALERT_HIGH_V) {
        text = tr(STR_ALERT_HIGH_V);
        color = TH_YELLOW;
        fg = TH_BG_DEEP;
    } else {
        text = v->alert == SCR_ALERT_USE_HI_JACK ? tr(STR_ALERT_USE_HI_JACK) : tr(STR_ALERT_USE_LO_JACK);
        color = TH_PANEL_HI;
        fg = TH_AMBER;
    }
    lcd_rect(x, y, w, 16, color);
    if (color == TH_PANEL_HI) {
        lcd_frame(x, y, w, 16, TH_AMBER);
    }
    lcd_utf8_align(x, (uint16_t)(y + 2u), w, TH_FONT_LABEL, text, fg, color, LCD_ALIGN_CENTER, 0);
}

static void dmm_draw_stats(const scr_dmm_view_t *v, uint16_t x, uint16_t y, uint16_t w) {
    const char *labels[3] = {tr(STR_STAT_MIN), tr(STR_STAT_AVG), tr(STR_STAT_MAX)};
    const char *values[3] = {v->stat_min, v->stat_avg, v->stat_max};
    uint16_t col_w = (uint16_t)(w / 3u);

    lcd_hline_dotted(x, y, w, TH_LINE, 2);
    for (uint8_t i = 0; i < 3u; ++i) {
        uint16_t cx = (uint16_t)(x + i * col_w);
        th_label((uint16_t)(cx + 4u), (uint16_t)(y + 5u), labels[i], TH_DIM);
        lcd_utf8_align((uint16_t)(cx + 30u), (uint16_t)(y + 3u), (uint16_t)(col_w - 34u), TH_FONT_BODY,
                       (v->stats_valid && values[i]) ? values[i] : "---", v->stats_valid ? TH_MUTED : TH_DIM,
                       TH_PANEL, LCD_ALIGN_RIGHT, 0);
        if (i) {
            lcd_rect(cx, (uint16_t)(y + 4u), 1, 16, TH_LINE_SOFT);
        }
    }
}

static const str_id_t diode_names[] = {
    STR_COUNT, STR_DIODE_SHORT, STR_DIODE_SCHOTTKY, STR_DIODE_SILICON, STR_DIODE_DOUBLE, STR_DIODE_LED,
    STR_DIODE_HIGH,
};

// Resistor colour code, RES_COLOR_* order (dmm_tools.h).
static const uint16_t res_band_colors[] = {
    RGB565(16, 16, 16),    RGB565(150, 75, 20),  RGB565(225, 35, 35),   RGB565(255, 140, 0),
    RGB565(255, 220, 0),   RGB565(0, 170, 70),   RGB565(40, 100, 235),  RGB565(160, 70, 210),
    RGB565(130, 130, 130), RGB565(250, 250, 250), RGB565(212, 175, 55), RGB565(192, 192, 192),
};

// Filled tag such as the continuity / sorting verdicts.
static uint16_t dmm_filled_tag(uint16_t x, uint16_t y, const char *text, uint16_t color) {
    uint16_t tw = th_tag_width(text);
    lcd_rect(x, y, tw, 14, color);
    lcd_utf8_align(x, (uint16_t)(y + 1u), tw, TH_FONT_LABEL, text, TH_BG_DEEP, color, LCD_ALIGN_CENTER, 0);
    return tw;
}

static uint16_t dmm_sort_color(uint8_t sort) {
    return sort == DMM_SORT_PASS ? TH_GREEN : TH_RED;
}

// REL on: "Δ +1.23%", the tolerance and the PASS / LOW / HIGH verdict.
static void dmm_draw_deviation(const scr_dmm_view_t *v, uint16_t x, uint16_t y) {
    char line[16];
    text_copy(line, "\xCE\x94 ", sizeof(line));   // Δ
    text_append(line, v->dev, sizeof(line));
    lcd_utf8_transparent(x, y, TH_FONT_BOLD, line, TH_CYAN);
    if (v->tol && v->sort != DMM_SORT_NONE) {
        static const str_id_t verdicts[] = {STR_SORT_PASS, STR_SORT_PASS, STR_SORT_LOW, STR_SORT_HIGH};
        char tol[10];
        uint16_t tx = (uint16_t)(x + lcd_utf8_width(TH_FONT_BOLD, line) + 10u);
        text_copy(tol, "\xC2\xB1", sizeof(tol));   // ±
        text_append(tol, v->tol, sizeof(tol));
        th_label(tx, (uint16_t)(y + 3u), tol, TH_MUTED);
        tx = (uint16_t)(tx + lcd_utf8_width(TH_FONT_LABEL, tol) + 8u);
        (void)dmm_filled_tag(tx, (uint16_t)(y + 2u), tr(verdicts[v->sort & 3u]), dmm_sort_color(v->sort));
    }
}

// Resistance: nearest E24 / E96 values and the E24 colour bands.
static void dmm_draw_eseries(const scr_dmm_view_t *v, uint16_t x, uint16_t y, uint16_t right) {
    uint16_t cx = x;
    th_label(cx, (uint16_t)(y + 3u), "E24", TH_DIM);
    cx = (uint16_t)(cx + 26u);
    lcd_utf8_transparent(cx, y, TH_FONT_BOLD, v->e24, TH_TEXT);
    cx = (uint16_t)(cx + lcd_utf8_width(TH_FONT_BOLD, v->e24) + 14u);
    th_label(cx, (uint16_t)(y + 3u), "E96", TH_DIM);
    cx = (uint16_t)(cx + 26u);
    lcd_utf8_transparent(cx, y, TH_FONT_BOLD, v->e96, TH_MUTED);
    if (v->band_count >= 3u) {
        enum { BODY_W = 58, BODY_H = 14, LEAD = 6 };
        uint16_t bx = (uint16_t)(right - BODY_W - LEAD);
        uint16_t by = (uint16_t)(y + 2u);
        lcd_rect((uint16_t)(bx - LEAD), (uint16_t)(by + BODY_H / 2u), (uint16_t)(BODY_W + 2u * LEAD), 1, TH_MUTED);
        lcd_rect(bx, by, BODY_W, BODY_H, RGB565(200, 175, 125));
        lcd_rect((uint16_t)(bx + 1u), (uint16_t)(by - 1u), (uint16_t)(BODY_W - 2u), 1, RGB565(200, 175, 125));
        lcd_rect((uint16_t)(bx + 1u), (uint16_t)(by + BODY_H), (uint16_t)(BODY_W - 2u), 1, RGB565(200, 175, 125));
        for (uint8_t i = 0; i < v->band_count; ++i) {
            uint8_t c = v->bands[i] < (uint8_t)(sizeof(res_band_colors) / sizeof(res_band_colors[0])) ? v->bands[i] : 0u;
            uint16_t px = i + 1u == v->band_count ? (uint16_t)(bx + BODY_W - 11u) : (uint16_t)(bx + 8u + i * 9u);
            lcd_rect(px, by, 5, BODY_H, res_band_colors[c]);
        }
    }
}

void scr_dmm_panel(const scr_dmm_view_t *v) {
    uint16_t py = dmm_panel_y(v);
    uint16_t ph = (uint16_t)(PANEL_BOTTOM - py);
    uint16_t accent = v->continuity ? TH_GREEN : TH_ACCENT_DMM;
    uint16_t value_color = TH_TEXT;
    uint16_t unit_color = accent;
    char unit_buf[8];
    const char *unit = pretty_unit(v->unit, unit_buf, sizeof(unit_buf));
    const char *value = v->value ? v->value : "";
    uint8_t numeric = text_is_numeric(value);
    uint16_t right = (uint16_t)(PANEL_X + PANEL_W - 12u);
    uint16_t unit_w = lcd_utf8_width(TH_FONT_TITLE, unit);
    uint16_t value_right = unit[0] ? (uint16_t)(right - unit_w - 10u) : right;
    uint16_t value_y = (uint16_t)(py + 56u);
    uint16_t x = (uint16_t)(PANEL_X + 12u);
    uint16_t info_y = (uint16_t)(py + 100u);

    if (v->alert == SCR_ALERT_LIVE_WIRE || v->alert == SCR_ALERT_DANGER_V) {
        value_color = TH_RED;
        unit_color = TH_RED;
    } else if (v->alert == SCR_ALERT_HIGH_V) {
        value_color = TH_YELLOW;
    } else if (v->continuity) {
        value_color = TH_GREEN;
    } else if (v->tol && v->sort != DMM_SORT_NONE) {
        value_color = dmm_sort_color(v->sort);
    }
    if (v->hold) {
        value_color = TH_MUTED;
    }
    if (value[0] == 'O' && value[1] == 'L') {
        value_color = TH_YELLOW;
    }

    th_panel(PANEL_X, py, PANEL_W, ph, accent, v->continuity);
    lcd_rect(PANEL_X, (uint16_t)(py + 8u), 3, (uint16_t)(ph - 16u), accent);

    // title row: mode name + range indicator
    lcd_utf8_transparent(x, (uint16_t)(py + 6u), TH_FONT_TITLE, tr(dmm_mode_long[v->mode]), accent);
    if (v->range_locked) {
        uint16_t tw = th_tag_width(tr(STR_RANGE_LOCKED));
        lcd_rect((uint16_t)(right - tw), (uint16_t)(py + 8u), tw, 14, TH_AMBER);
        lcd_utf8_align((uint16_t)(right - tw), (uint16_t)(py + 9u), tw, TH_FONT_LABEL, tr(STR_RANGE_LOCKED),
                       TH_BG_DEEP, TH_AMBER, LCD_ALIGN_CENTER, 0);
    } else {
        lcd_utf8_align((uint16_t)(right - 140u), (uint16_t)(py + 10u), 140, TH_FONT_LABEL,
                       v->auto_range ? tr(STR_AUTO_RANGE) : tr(STR_MANUAL_RANGE), TH_DIM, TH_PANEL,
                       LCD_ALIGN_RIGHT, 0);
    }

    // status row: hold / rel / continuity tags, or alert
    {
        uint16_t sx = x;
        uint16_t sy = (uint16_t)(py + 36u);
        if (v->hold) {
            sx = (uint16_t)(sx + th_tag(sx, sy, tr(STR_HOLD), TH_RED, TH_PANEL) + 4u);
        }
        if (v->rel) {
            char ref[40];
            text_copy(ref, tr(STR_REL), sizeof(ref));
            if (v->rel_ref && v->rel_ref[0]) {
                text_append(ref, " ", sizeof(ref));
                text_append(ref, v->rel_ref, sizeof(ref));
                if (unit[0] && text_is_numeric(v->rel_ref)) {
                    text_append(ref, " ", sizeof(ref));
                    text_append(ref, unit, sizeof(ref));
                }
            }
            sx = (uint16_t)(sx + th_tag(sx, sy, ref, TH_CYAN, TH_PANEL) + 4u);
        }
        if (v->continuity) {
            uint16_t tw = th_tag_width(tr(STR_CONTINUITY));
            lcd_rect(sx, sy, tw, 14, TH_GREEN);
            lcd_utf8_align(sx, (uint16_t)(sy + 1u), tw, TH_FONT_LABEL, tr(STR_CONTINUITY), TH_BG_DEEP, TH_GREEN,
                           LCD_ALIGN_CENTER, 0);
        } else if (!v->hold && !v->rel) {
            dmm_draw_alert(v, (uint16_t)(right - 180u), (uint16_t)(sy - 1u), 180);
        }
    }

    // main reading
    if (numeric) {
        lcd_utf8_align(x, value_y, (uint16_t)(value_right - x), TH_FONT_DIGITS, value, value_color, TH_PANEL,
                       LCD_ALIGN_RIGHT, 0);
    } else {
        lcd_utf8_align(x, (uint16_t)(value_y + 4u), (uint16_t)(value_right - x), TH_FONT_TITLE, value,
                       value_color, TH_PANEL, LCD_ALIGN_RIGHT, 0);
    }
    if (unit[0]) {
        lcd_utf8_transparent((uint16_t)(right - unit_w), (uint16_t)(value_y + 4u), TH_FONT_TITLE, unit, unit_color);
    }
    lcd_hline_dotted(x, (uint16_t)(value_y + 38u), (uint16_t)(right - x), TH_LINE_SOFT, 2);

    // secondary information line: deviation / sorting, dB readouts, standard
    // values, diode class, break counter, key hints
    if (v->dev_valid) {
        dmm_draw_deviation(v, x, info_y);
    } else if (v->eseries_valid) {
        dmm_draw_eseries(v, x, info_y, right);
    } else if (v->db_valid) {
        char line[32];
        text_copy(line, "dBV ", sizeof(line));
        text_append(line, v->dbv, sizeof(line));
        text_append(line, "   dBu ", sizeof(line));
        text_append(line, v->dbu, sizeof(line));
        lcd_utf8_transparent(x, info_y, TH_FONT_BODY, line, TH_CYAN);
    } else if (v->diode_class && v->diode_class < (uint8_t)(sizeof(diode_names) / sizeof(diode_names[0]))) {
        lcd_utf8_transparent(x, (uint16_t)(info_y + 2u), TH_FONT_LABEL, tr(diode_names[v->diode_class]),
                             v->diode_class == METER_DIODE_SHORT ? TH_GREEN : TH_CYAN);
    }
    if (v->breaks_valid) {
        char tag[20];
        char n[11];
        text_copy(tag, tr(STR_BREAKS), sizeof(tag));
        text_append(tag, " ", sizeof(tag));
        text_u32(n, v->breaks);
        text_append(tag, n, sizeof(tag));
        if (v->breaks) {
            (void)dmm_filled_tag((uint16_t)(right - th_tag_width(tag)), (uint16_t)(info_y + 2u), tag, TH_RED);
        } else {
            (void)th_tag((uint16_t)(right - th_tag_width(tag)), (uint16_t)(info_y + 2u), tag, TH_MUTED, TH_PANEL);
        }
    }
    {
        char hint[64];
        hint[0] = 0;
        if (v->stats_valid) {
            char n[8];
            uint16_t c = v->stat_count;
            uint8_t k = 0;
            char tmp[6];
            do {
                tmp[k++] = (char)('0' + c % 10u);
                c /= 10u;
            } while (c && k < 5u);
            n[0] = 'n';
            n[1] = '=';
            for (uint8_t i = 0; i < k; ++i) {
                n[2u + i] = tmp[k - 1u - i];
            }
            n[2u + k] = 0;
            text_copy(hint, n, sizeof(hint));
            if (v->stat_unit && v->stat_unit[0]) {
                char ub[8];
                text_append(hint, " ", sizeof(hint));
                text_append(hint, pretty_unit(v->stat_unit, ub, sizeof(ub)), sizeof(hint));
            }
            text_append(hint, "  ", sizeof(hint));
        }
        if (v->range_lockable || v->range_locked) {
            text_append(hint, tr(STR_KEY_RANGE), sizeof(hint));
            text_append(hint, "  ", sizeof(hint));
        }
        if (v->tol_hint) {
            text_append(hint, tr(STR_KEY_TOL), sizeof(hint));
            text_append(hint, "  ", sizeof(hint));
        }
        text_append(hint, tr(STR_KEY_RESET), sizeof(hint));
        lcd_utf8_align(x, (uint16_t)(info_y + 18u), (uint16_t)(right - x), TH_FONT_LABEL, hint, TH_DIM, TH_PANEL,
                       LCD_ALIGN_RIGHT, 0);
    }

    // stats row (shown in the statistics unit)
    dmm_draw_stats(v, x, (uint16_t)(py + ph - 30u), (uint16_t)(right - x));
}

void scr_dmm_softkeys(const scr_dmm_view_t *v) {
    uint8_t group = dmm_group_of(v->mode);
    const char *labels[4] = {tr(STR_DMM_CHIP_VOHM), tr(STR_DMM_CHIP_TEST), tr(STR_DMM_CHIP_SENSE),
                             tr(STR_DMM_CHIP_CURRENT)};
    const char *hints[4] = {tr(STR_DMM_GROUP_VOHM), tr(STR_DMM_GROUP_TEST), tr(STR_DMM_GROUP_SENSE),
                            tr(STR_DMM_GROUP_CURRENT_1)};

    lcd_rect(0, TH_SOFT_Y, LCD_WIDTH, TH_SOFT_H, TH_BG);
    for (uint8_t i = 0; i < 4u; ++i) {
        uint16_t cx = (uint16_t)(TH_CHIP_X + i * (TH_CHIP_W + TH_CHIP_GAP));
        uint16_t cy = (uint16_t)(TH_SOFT_Y + 1u);
        uint8_t active = group == i;
        if (!active && i == 3u) {
            // the current group needs two hint lines
            th_chip(cx, cy, TH_CHIP_W, TH_CHIP_H, labels[i], 0, TH_ACCENT_DMM, TH_CHIP_NORMAL);
            lcd_utf8_align((uint16_t)(cx + 2u), (uint16_t)(cy + 14u), (uint16_t)(TH_CHIP_W - 4u), TH_FONT_LABEL,
                           hints[i], TH_MUTED, TH_PANEL, LCD_ALIGN_CENTER, 0);
            lcd_utf8_align((uint16_t)(cx + 2u), (uint16_t)(cy + 25u), (uint16_t)(TH_CHIP_W - 4u), TH_FONT_LABEL,
                           tr(STR_DMM_GROUP_CURRENT_2), TH_MUTED, TH_PANEL, LCD_ALIGN_CENTER, 0);
        } else {
            th_chip(cx, cy, TH_CHIP_W, TH_CHIP_H, labels[i], active ? tr(dmm_mode_short[v->mode]) : hints[i],
                    TH_ACCENT_DMM, active ? TH_CHIP_ACTIVE : TH_CHIP_NORMAL);
        }
    }
}

void scr_dmm(const scr_dmm_view_t *v) {
    scr_fill_background();
    if (v->chrome) {
        scr_header(&v->status, tr(STR_MULTIMETER), TH_ACCENT_DMM);
    } else {
        scr_micro_status(&v->status, tr(STR_MULTIMETER), TH_ACCENT_DMM);
    }
    scr_dmm_panel(v);
    if (v->show_softkeys) {
        scr_dmm_softkeys(v);
    }
}

// ---------------------------------------------------------------------------
// signal generator
// ---------------------------------------------------------------------------

static const str_id_t wave_long[SIGGEN_WAVE_COUNT] = {
    STR_WAVE_SINE, STR_WAVE_RECT, STR_WAVE_SAW, STR_WAVE_HALF, STR_WAVE_FULL, STR_WAVE_PSTEP, STR_WAVE_RSTEP,
    STR_WAVE_EXP_UP, STR_WAVE_EXP_DN, STR_WAVE_DC, STR_WAVE_MULTI, STR_WAVE_SINK, STR_WAVE_LORENTZ,
    STR_WAVE_TRIANGLE, STR_WAVE_NOISE, STR_WAVE_ARB,
};
static const char *const wave_short[SIGGEN_WAVE_COUNT] = {
    "SIN", "SQR", "SAW", "HALF", "FULL", "STP+", "STP-", "EXP+", "EXP-", "DC", "MULTI", "SINK", "LOR",
    "TRI", "NOISE", "ARB",
};
static const char *const freq_units[3] = {"Hz", "kHz", "MHz"};

static uint16_t gen_panel_y(const scr_gen_view_t *v) {
    return v->chrome ? PANEL_Y_WINDOWED : PANEL_Y_IMMERSIVE;
}

static void gen_draw_wave(const scr_gen_view_t *v, uint16_t x, uint16_t y, uint16_t w, uint16_t h) {
    uint16_t plot_x0 = (uint16_t)(x + 4u);
    uint16_t plot_w = (uint16_t)(w - 8u);
    int16_t center = (int16_t)(y + h / 2u);
    int16_t amp = (int16_t)(h / 2u - 8u);
    int16_t prev_x = (int16_t)plot_x0;
    int16_t prev_y;

    th_graticule(x, y, w, h, 8, 4, TH_BG_DEEP);
    if (!v->preview) {
        return;
    }
    prev_y = v->preview(0, plot_w, center, amp);
    for (uint16_t px = 2; px <= plot_w; px = (uint16_t)(px + 2u)) {
        int16_t sx = (int16_t)(plot_x0 + px);
        int16_t sy = v->preview(px, plot_w, center, amp);
        lcd_line(prev_x, prev_y, sx, sy, TH_ACCENT_GEN);
        lcd_line(prev_x, (int16_t)(prev_y + 1), sx, (int16_t)(sy + 1), lcd_blend(TH_BG_DEEP, TH_ACCENT_GEN, 120));
        prev_x = sx;
        prev_y = sy;
    }
}

static void gen_draw_output(const scr_gen_view_t *v, uint16_t x, uint16_t y, uint16_t w, uint16_t h) {
    uint16_t color = v->running ? TH_GREEN : TH_RED;
    char freq[16];

    th_panel(x, y, w, h, v->running ? TH_GREEN : TH_LINE, 0);
    th_label((uint16_t)(x + 8u), (uint16_t)(y + 6u), tr(STR_GEN_OUTPUT), TH_MUTED);
    th_led((uint16_t)(x + w - 18u), (uint16_t)(y + 7u), v->running, color, 0);
    lcd_utf8_align(x, (uint16_t)(y + 26u), w, TH_FONT_TITLE, v->running ? tr(STR_ON) : tr(STR_OFF), color,
                   TH_PANEL, LCD_ALIGN_CENTER, 0);

    // frequency summary
    freq[0] = 0;
    if (v->wave == SIGGEN_WAVE_ARBITRARY) {
        text_copy(freq, v->arb_name ? v->arb_name : tr(STR_GEN_NO_FILE), sizeof(freq));
    } else {
        // strip leading zeros of the 4-digit field
        uint8_t i = 0;
        while (i < 3u && v->freq_digits[i] == '0') {
            ++i;
        }
        text_copy(freq, &v->freq_digits[i], sizeof(freq));
        text_append(freq, " ", sizeof(freq));
        text_append(freq, freq_units[v->freq_unit < 3u ? v->freq_unit : 0u], sizeof(freq));
    }
    lcd_hline_dotted((uint16_t)(x + 6u), (uint16_t)(y + 58u), (uint16_t)(w - 12u), TH_LINE_SOFT, 2);
    lcd_utf8_align((uint16_t)(x + 2u), (uint16_t)(y + 64u), (uint16_t)(w - 4u), TH_FONT_BODY, freq, TH_TEXT,
                   TH_PANEL, LCD_ALIGN_CENTER, 0);
    {
        char amp[8] = {v->amp_digits[0], '.', v->amp_digits[1], ' ', 'V', 'p', 'p', 0};
        lcd_utf8_align((uint16_t)(x + 2u), (uint16_t)(y + 84u), (uint16_t)(w - 4u), TH_FONT_BODY, amp, TH_MUTED,
                       TH_PANEL, LCD_ALIGN_CENTER, 0);
    }
    if (v->status.sweep_active || v->status.fm_active) {
        uint16_t tx = (uint16_t)(x + 8u);
        if (v->status.sweep_active) {
            tx = (uint16_t)(tx + th_tag(tx, (uint16_t)(y + h - 20u), tr(STR_CHIP_SWEEP), TH_VIOLET, TH_PANEL) + 4u);
        }
        if (v->status.fm_active) {
            (void)th_tag(tx, (uint16_t)(y + h - 20u), tr(STR_CHIP_FM), TH_VIOLET, TH_PANEL);
        }
    }
}

void scr_gen_preview(const scr_gen_view_t *v) {
    uint16_t py = gen_panel_y(v);
    uint16_t ph = (uint16_t)(PANEL_BOTTOM - py);
    uint8_t wave = v->wave < SIGGEN_WAVE_COUNT ? v->wave : 0u;

    th_panel(PANEL_X, py, PANEL_W, ph, TH_ACCENT_GEN, 0);
    lcd_rect(PANEL_X, (uint16_t)(py + 8u), 3, (uint16_t)(ph - 16u), TH_ACCENT_GEN);
    lcd_utf8_transparent((uint16_t)(PANEL_X + 12u), (uint16_t)(py + 6u), TH_FONT_TITLE, tr(wave_long[wave]),
                         TH_ACCENT_GEN);
    gen_draw_wave(v, (uint16_t)(PANEL_X + 12u), (uint16_t)(py + 36u), 196, (uint16_t)(ph - 44u));
    gen_draw_output(v, (uint16_t)(PANEL_X + 216u), (uint16_t)(py + 36u), 84, (uint16_t)(ph - 44u));
}

// A chip whose value is an editable digit field; the selected digit is underlined.
static void gen_digit_chip(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const char *label, const char *digits,
                           uint8_t count, const char *suffix, uint8_t active, uint8_t enabled, int8_t sel,
                           uint8_t dot_after /* 0xFF = none */) {
    uint16_t fg = active ? TH_BG_DEEP : (enabled ? TH_TEXT : TH_DIM);
    uint16_t total_w;
    uint16_t dx;
    uint16_t dy = (uint16_t)(y + h - TH_FONT_BOLD->height - 3u);
    uint16_t suffix_w = suffix ? lcd_utf8_width(TH_FONT_LABEL, suffix) : 0u;

    th_chip(x, y, w, h, label, 0, TH_ACCENT_GEN,
            active ? TH_CHIP_ACTIVE : (enabled ? TH_CHIP_NORMAL : TH_CHIP_DISABLED));
    if (!enabled) {
        lcd_utf8_align((uint16_t)(x + 2u), dy, (uint16_t)(w - 4u), TH_FONT_BOLD, "--", TH_DIM, TH_BG,
                       LCD_ALIGN_CENTER, 0);
        return;
    }
    total_w = (uint16_t)(count * TH_FONT_BOLD->width + (dot_after != 0xFFu ? 6u : 0u) +
                         (suffix_w ? suffix_w + 4u : 0u));
    dx = (uint16_t)(x + (w > total_w ? (w - total_w) / 2u : 2u));
    for (uint8_t i = 0; i < count; ++i) {
        char ch[2] = {digits[i], 0};
        lcd_utf8_transparent(dx, dy, TH_FONT_BOLD, ch, fg);
        if (active && sel == (int8_t)i) {
            lcd_rect(dx, (uint16_t)(dy + TH_FONT_BOLD->height - 1u), TH_FONT_BOLD->width, 2, TH_BG_DEEP);
        }
        dx = (uint16_t)(dx + TH_FONT_BOLD->width);
        if (dot_after == i) {
            lcd_utf8_transparent(dx, dy, TH_FONT_BOLD, ".", fg);
            dx = (uint16_t)(dx + 6u);
        }
    }
    if (suffix) {
        uint8_t unit_sel = (uint8_t)(active && sel == (int8_t)count);
        dx = (uint16_t)(dx + 4u);
        lcd_utf8_transparent(dx, (uint16_t)(dy + 4u), TH_FONT_LABEL, suffix, fg);
        if (unit_sel) {
            lcd_rect(dx, (uint16_t)(dy + TH_FONT_BOLD->height - 1u), suffix_w, 2, TH_BG_DEEP);
        }
    }
}

void scr_gen_params(const scr_gen_view_t *v) {
    uint8_t wave = v->wave < SIGGEN_WAVE_COUNT ? v->wave : 0u;
    uint16_t y = (uint16_t)(TH_SOFT_Y + 3u);
    uint16_t x0 = TH_CHIP_X;
    uint16_t step = TH_CHIP_W + TH_CHIP_GAP;
    uint8_t arb = wave == SIGGEN_WAVE_ARBITRARY;

    lcd_rect(0, TH_SOFT_Y, LCD_WIDTH, TH_SOFT_H, TH_BG);

    // WAVE
    th_chip(x0, y, TH_CHIP_W, TH_CHIP_H, tr(STR_GEN_WAVE), wave_short[wave], TH_ACCENT_GEN,
            v->param == 0u ? TH_CHIP_ACTIVE : TH_CHIP_NORMAL);
    // FREQ (or file name for arbitrary)
    if (arb) {
        th_chip((uint16_t)(x0 + step), y, TH_CHIP_W, TH_CHIP_H, tr(STR_GEN_FREQ),
                v->arb_name ? v->arb_name : tr(STR_GEN_NO_FILE), TH_ACCENT_GEN,
                v->param == 1u ? TH_CHIP_ACTIVE : TH_CHIP_NORMAL);
    } else {
        gen_digit_chip((uint16_t)(x0 + step), y, TH_CHIP_W, TH_CHIP_H, tr(STR_GEN_FREQ), v->freq_digits, 4,
                       freq_units[v->freq_unit < 3u ? v->freq_unit : 0u], v->param == 1u, 1,
                       (int8_t)v->edit_pos, 0xFF);
    }
    // DUTY (or point count for arbitrary)
    if (arb) {
        char pts[12];
        text_copy(pts, v->arb_points ? v->arb_points : "0", sizeof(pts));
        text_append(pts, " ", sizeof(pts));
        text_append(pts, tr(STR_GEN_POINTS), sizeof(pts));
        th_chip((uint16_t)(x0 + step * 2u), y, TH_CHIP_W, TH_CHIP_H, tr(STR_GEN_DUTY), pts, TH_ACCENT_GEN,
                v->param == 2u ? TH_CHIP_ACTIVE : TH_CHIP_NORMAL);
    } else {
        gen_digit_chip((uint16_t)(x0 + step * 2u), y, TH_CHIP_W, TH_CHIP_H, tr(STR_GEN_DUTY), v->duty_digits, 3,
                       "%", v->param == 2u, v->duty_enabled, (int8_t)v->edit_pos, 0xFF);
    }
    // AMP
    gen_digit_chip((uint16_t)(x0 + step * 3u), y, TH_CHIP_W, TH_CHIP_H, tr(STR_GEN_AMP), v->amp_digits, 2, "V",
                   v->param == 3u, 1, (int8_t)v->edit_pos, 0);
}

static void sweep_row(uint16_t x, uint16_t y, uint16_t w, const char *label, const char *value, uint8_t selected,
                      uint8_t enabled) {
    uint16_t bg = selected ? TH_PANEL_HI : TH_PANEL;
    uint16_t fg = enabled ? TH_TEXT : TH_DIM;

    lcd_rect(x, y, w, 18, bg);
    if (selected) {
        lcd_rect(x, y, 3, 18, TH_ACCENT_GEN);
    }
    th_label((uint16_t)(x + 10u), (uint16_t)(y + 3u), label, enabled ? TH_MUTED : TH_DIM);
    if (value) {
        lcd_utf8_align((uint16_t)(x + 120u), (uint16_t)(y + 1u), (uint16_t)(w - 128u), TH_FONT_BOLD, value, fg, bg,
                       LCD_ALIGN_RIGHT, 0);
    }
}

static void sweep_row_digits(uint16_t x, uint16_t y, uint16_t w, const char *label, const char *digits,
                             const char *unit, uint8_t selected, uint8_t enabled, uint8_t editing,
                             uint8_t edit_index) {
    uint16_t fg = enabled ? TH_TEXT : TH_DIM;
    uint16_t unit_w = lcd_utf8_width(TH_FONT_LABEL, unit);
    uint16_t total = (uint16_t)(4u * TH_FONT_BOLD->width + 6u + unit_w);
    uint16_t dx = (uint16_t)(x + w - 8u - total);

    sweep_row(x, y, w, label, 0, selected, enabled);
    for (uint8_t i = 0; i < 4u; ++i) {
        char ch[2] = {digits[i], 0};
        uint8_t hi = (uint8_t)(editing && edit_index == i);
        if (hi) {
            lcd_rect(dx, (uint16_t)(y + 1u), TH_FONT_BOLD->width, 16, TH_ACCENT_GEN);
        }
        lcd_utf8_transparent(dx, (uint16_t)(y + 1u), TH_FONT_BOLD, ch, hi ? TH_BG_DEEP : fg);
        dx = (uint16_t)(dx + TH_FONT_BOLD->width);
    }
    dx = (uint16_t)(dx + 6u);
    if (editing && edit_index == 4u) {
        lcd_rect((uint16_t)(dx - 2u), (uint16_t)(y + 1u), (uint16_t)(unit_w + 4u), 16, TH_ACCENT_GEN);
        lcd_utf8_transparent(dx, (uint16_t)(y + 4u), TH_FONT_LABEL, unit, TH_BG_DEEP);
    } else {
        lcd_utf8_transparent(dx, (uint16_t)(y + 4u), TH_FONT_LABEL, unit, fg);
    }
}

void scr_gen_sweep_menu(const scr_gen_view_t *v) {
    const str_id_t sweep_modes[3] = {STR_OFF, STR_GEN_LINEAR, STR_GEN_LOG};
    const str_id_t fm_waves[3] = {STR_GEN_SINE, STR_GEN_TRIANGLE, STR_GEN_SQUARE};
    uint16_t x = 32;
    uint16_t y = 26;
    uint16_t w = 256;
    uint16_t h = 176;
    uint16_t ry = (uint16_t)(y + 24u);
    uint16_t rw = (uint16_t)(w - 8u);
    uint16_t rx = (uint16_t)(x + 4u);
    uint8_t sweep_on = v->sweep_mode != 0u;
    uint8_t fm_on = v->fm_mode != 0u;

    if (!v->sweep_menu) {
        return;
    }
    th_dialog(x, y, w, h, tr(STR_GEN_SWEEP_TITLE), TH_ACCENT_GEN);

    sweep_row(rx, ry, rw, tr(STR_GEN_SWEEP_MODE), tr(sweep_modes[v->sweep_mode < 3u ? v->sweep_mode : 0u]),
              v->sweep_row == 0u, 1);
    ry = (uint16_t)(ry + 19u);
    sweep_row_digits(rx, ry, rw, tr(STR_GEN_SWEEP_TIME), v->sweep_ms, "ms", v->sweep_row == 1u, sweep_on,
                     (uint8_t)(v->sweep_edit && v->sweep_row == 1u), v->sweep_edit_index);
    ry = (uint16_t)(ry + 19u);
    sweep_row_digits(rx, ry, rw, tr(STR_GEN_START_FREQ), v->sweep_start,
                     freq_units[v->sweep_start_unit < 3u ? v->sweep_start_unit : 0u], v->sweep_row == 2u, sweep_on,
                     (uint8_t)(v->sweep_edit && v->sweep_row == 2u), v->sweep_edit_index);
    ry = (uint16_t)(ry + 19u);
    sweep_row_digits(rx, ry, rw, tr(STR_GEN_STOP_FREQ), v->sweep_stop,
                     freq_units[v->sweep_stop_unit < 3u ? v->sweep_stop_unit : 0u], v->sweep_row == 3u, sweep_on,
                     (uint8_t)(v->sweep_edit && v->sweep_row == 3u), v->sweep_edit_index);
    ry = (uint16_t)(ry + 22u);
    lcd_hline_dotted(rx, (uint16_t)(ry - 2u), rw, TH_LINE, 2);
    sweep_row(rx, ry, rw, tr(STR_GEN_FM_MODE), tr(fm_on ? STR_ON : STR_OFF), v->sweep_row == 4u, 1);
    ry = (uint16_t)(ry + 19u);
    sweep_row(rx, ry, rw, tr(STR_GEN_FM_WAVE), tr(fm_waves[v->fm_source < 3u ? v->fm_source : 0u]),
              v->sweep_row == 5u, fm_on);
    ry = (uint16_t)(ry + 19u);
    sweep_row_digits(rx, ry, rw, tr(STR_GEN_FM_FREQ), v->fm_freq, freq_units[v->fm_unit < 3u ? v->fm_unit : 0u],
                     v->sweep_row == 6u, fm_on, (uint8_t)(v->sweep_edit && v->sweep_row == 6u),
                     v->sweep_edit_index);

    lcd_utf8_align(x, (uint16_t)(y + h - 14u), w, TH_FONT_LABEL, tr(STR_GEN_HINT_CLOSE), TH_DIM, TH_PANEL,
                   LCD_ALIGN_CENTER, 0);
}

void scr_gen(const scr_gen_view_t *v) {
    scr_fill_background();
    if (v->chrome) {
        scr_header(&v->status, tr(STR_SIGNAL_GENERATOR), TH_ACCENT_GEN);
    } else {
        scr_micro_status(&v->status, tr(STR_SIGNAL_GENERATOR), TH_ACCENT_GEN);
    }
    scr_gen_preview(v);
    if (v->show_softkeys) {
        scr_gen_params(v);
    }
    scr_gen_sweep_menu(v);
}

// ---------------------------------------------------------------------------
// main menu
// ---------------------------------------------------------------------------

static void menu_icon(uint8_t index, uint16_t x, uint16_t y, uint16_t color) {
    // 46 x 52 icon area
    if (index == 0u) {
        // multimeter: body, display, jacks
        lcd_frame((uint16_t)(x + 3u), y, 40, 52, color);
        lcd_rect((uint16_t)(x + 8u), (uint16_t)(y + 6u), 30, 14, TH_BG_DEEP);
        lcd_frame((uint16_t)(x + 8u), (uint16_t)(y + 6u), 30, 14, color);
        lcd_utf8_transparent((uint16_t)(x + 11u), (uint16_t)(y + 7u), TH_FONT_LABEL, "1.23", color);
        lcd_utf8_transparent((uint16_t)(x + 13u), (uint16_t)(y + 24u), TH_FONT_LABEL, "V Ω A", color);
        for (uint8_t i = 0; i < 3u; ++i) {
            uint16_t px = (uint16_t)(x + 10u + i * 10u);
            lcd_frame(px, (uint16_t)(y + 40u), 7, 7, color);
            lcd_rect((uint16_t)(px + 2u), (uint16_t)(y + 42u), 3, 3, color);
        }
    } else if (index == 1u) {
        // oscilloscope: screen with grid and trace
        lcd_frame(x, (uint16_t)(y + 6u), 46, 40, color);
        for (uint16_t gx = (uint16_t)(x + 11u); gx < (uint16_t)(x + 44u); gx = (uint16_t)(gx + 11u)) {
            for (uint16_t gy = (uint16_t)(y + 8u); gy < (uint16_t)(y + 45u); gy = (uint16_t)(gy + 3u)) {
                lcd_rect(gx, gy, 1, 1, TH_LINE);
            }
        }
        for (uint16_t gy = (uint16_t)(y + 16u); gy < (uint16_t)(y + 45u); gy = (uint16_t)(gy + 10u)) {
            lcd_hline_dotted((uint16_t)(x + 2u), gy, 43, TH_LINE, 3);
        }
        lcd_line((int16_t)(x + 3u), (int16_t)(y + 36u), (int16_t)(x + 11u), (int16_t)(y + 14u), TH_AMBER);
        lcd_line((int16_t)(x + 11u), (int16_t)(y + 14u), (int16_t)(x + 22u), (int16_t)(y + 38u), TH_AMBER);
        lcd_line((int16_t)(x + 22u), (int16_t)(y + 38u), (int16_t)(x + 33u), (int16_t)(y + 14u), TH_AMBER);
        lcd_line((int16_t)(x + 33u), (int16_t)(y + 14u), (int16_t)(x + 42u), (int16_t)(y + 36u), TH_AMBER);
        lcd_line((int16_t)(x + 3u), (int16_t)(y + 30u), (int16_t)(x + 42u), (int16_t)(y + 22u), TH_CYAN);
    } else if (index == 2u) {
        // generator: square + sine
        lcd_frame(x, (uint16_t)(y + 6u), 46, 40, color);
        lcd_line((int16_t)(x + 5u), (int16_t)(y + 36u), (int16_t)(x + 11u), (int16_t)(y + 36u), color);
        lcd_line((int16_t)(x + 11u), (int16_t)(y + 36u), (int16_t)(x + 11u), (int16_t)(y + 16u), color);
        lcd_line((int16_t)(x + 11u), (int16_t)(y + 16u), (int16_t)(x + 21u), (int16_t)(y + 16u), color);
        lcd_line((int16_t)(x + 21u), (int16_t)(y + 16u), (int16_t)(x + 21u), (int16_t)(y + 36u), color);
        lcd_line((int16_t)(x + 21u), (int16_t)(y + 36u), (int16_t)(x + 31u), (int16_t)(y + 36u), color);
        lcd_line((int16_t)(x + 31u), (int16_t)(y + 36u), (int16_t)(x + 31u), (int16_t)(y + 16u), color);
        lcd_line((int16_t)(x + 31u), (int16_t)(y + 16u), (int16_t)(x + 41u), (int16_t)(y + 16u), color);
        lcd_hline_dotted((uint16_t)(x + 2u), (uint16_t)(y + 26u), 43, TH_LINE, 3);
    } else {
        // settings: gear
        static const int8_t outer[][2] = {
            {19, 10}, {27, 10}, {28, 16}, {31, 17}, {36, 13}, {41, 18},
            {37, 23}, {38, 26}, {43, 26}, {43, 30}, {38, 30}, {37, 33},
            {41, 38}, {36, 43}, {31, 39}, {28, 40}, {27, 46}, {19, 46},
            {18, 40}, {15, 39}, {10, 43}, {5, 38}, {9, 33}, {8, 30},
            {3, 30}, {3, 26}, {8, 26}, {9, 23}, {5, 18}, {10, 13},
            {15, 17}, {18, 16},
        };
        static const int8_t inner[][2] = {
            {23, 20}, {28, 22}, {31, 25}, {32, 28}, {31, 31}, {28, 34},
            {23, 36}, {18, 34}, {15, 31}, {14, 28}, {15, 25}, {18, 22},
        };
        for (uint8_t i = 0; i < (uint8_t)(sizeof(outer) / sizeof(outer[0])); ++i) {
            uint8_t next = (uint8_t)((i + 1u) % (uint8_t)(sizeof(outer) / sizeof(outer[0])));
            lcd_line((int16_t)(x + outer[i][0]), (int16_t)(y + outer[i][1]),
                     (int16_t)(x + outer[next][0]), (int16_t)(y + outer[next][1]), color);
        }
        for (uint8_t i = 0; i < (uint8_t)(sizeof(inner) / sizeof(inner[0])); ++i) {
            uint8_t next = (uint8_t)((i + 1u) % (uint8_t)(sizeof(inner) / sizeof(inner[0])));
            lcd_line((int16_t)(x + inner[i][0]), (int16_t)(y + inner[i][1]),
                     (int16_t)(x + inner[next][0]), (int16_t)(y + inner[next][1]), color);
        }
    }
}

static uint16_t menu_accent(uint8_t index) {
    if (index == 1u) {
        return TH_ACCENT_SCOPE;
    }
    if (index == 2u) {
        return TH_ACCENT_GEN;
    }
    if (index == 3u) {
        return TH_ACCENT_SET;
    }
    return TH_ACCENT_DMM;
}

static void menu_tile(uint8_t index, uint8_t selected, uint16_t x, uint16_t y, uint16_t w, uint16_t h) {
    static const str_id_t labels[4] = {STR_MULTIMETER, STR_OSCILLOSCOPE, STR_SIGNAL_GENERATOR, STR_SETTINGS};
    static const char *const keys[4] = {"F1", "F2", "F3", "F4"};
    uint16_t accent = menu_accent(index);
    char l1[24];
    char l2[24];
    uint16_t bg = selected ? TH_PANEL_HI : TH_PANEL;

    th_panel(x, y, w, h, accent, selected);
    if (selected) {
        lcd_rect((uint16_t)(x + 1u), (uint16_t)(y + 1u), (uint16_t)(w - 2u), 3, accent);
    }
    // key hint top-left
    lcd_utf8_transparent((uint16_t)(x + 6u), (uint16_t)(y + 7u), TH_FONT_LABEL, keys[index],
                         selected ? accent : TH_DIM);
    menu_icon(index, (uint16_t)(x + (w - 46u) / 2u), (uint16_t)(y + 26u), selected ? accent : TH_MUTED);

    wrap_two_lines(tr(labels[index]), TH_FONT_LABEL, (uint16_t)(w - 2u), l1, l2, sizeof(l1));
    lcd_utf8_align((uint16_t)(x + 1u), (uint16_t)(y + h - (l2[0] ? 36u : 30u)), (uint16_t)(w - 2u),
                   TH_FONT_LABEL, l1, selected ? TH_TEXT : TH_MUTED, bg, LCD_ALIGN_CENTER, 0);
    if (l2[0]) {
        lcd_utf8_align((uint16_t)(x + 1u), (uint16_t)(y + h - 22u), (uint16_t)(w - 2u), TH_FONT_LABEL, l2,
                       selected ? TH_TEXT : TH_MUTED, bg, LCD_ALIGN_CENTER, 0);
    }
    if (selected) {
        lcd_rect((uint16_t)(x + 10u), (uint16_t)(y + h - 9u), (uint16_t)(w - 20u), 3, accent);
    }
}

void scr_menu(const scr_menu_view_t *v) {
    scr_fill_background();
    lcd_rect(0, 0, LCD_WIDTH, TH_HEADER_H, TH_BG_DEEP);
    lcd_rect(0, (uint16_t)(TH_HEADER_H - 1u), LCD_WIDTH, 1, TH_LINE);
    lcd_rect(0, 0, 4, (uint16_t)(TH_HEADER_H - 1u), TH_TEXT);
    lcd_utf8_transparent(12, 3, TH_FONT_BOLD, tr(STR_MENU), TH_TEXT);
    (void)draw_status_right(&v->status, 5, 316, TH_BG_DEEP);

    for (uint8_t i = 0; i < 4u; ++i) {
        menu_tile(i, v->selected == i, (uint16_t)(6u + i * 78u), 36, 74, 166);
    }
    lcd_utf8_align(0, 218, LCD_WIDTH, TH_FONT_LABEL, "F1 · F2 · F3 · F4   ◄ ► OK", TH_DIM, TH_BG,
                   LCD_ALIGN_CENTER, 0);
}

// ---------------------------------------------------------------------------
// settings
// ---------------------------------------------------------------------------

static const char *settings_value(const scr_settings_view_t *v, uint8_t row) {
    static const str_id_t beep[5] = {STR_LEVEL_OFF, STR_LEVEL_LOW, STR_LEVEL_MEDIUM, STR_LEVEL_HIGH, STR_LEVEL_MAX};
    static const str_id_t bright[5] = {STR_BRIGHT_DIM, STR_BRIGHT_LOW, STR_BRIGHT_MEDIUM, STR_BRIGHT_HIGH,
                                       STR_BRIGHT_BRIGHT};
    static const str_id_t start[4] = {STR_START_MENU, STR_START_DMM, STR_START_SCOPE, STR_START_GEN};
    static const str_id_t sleep[4] = {STR_SLEEP_OFF, STR_SLEEP_10, STR_SLEEP_20, STR_SLEEP_30};

    if (row == 0u) {
        return tr(beep[v->beep_level < 5u ? v->beep_level : 0u]);
    }
    if (row == 1u) {
        return tr(bright[v->brightness_level < 5u ? v->brightness_level : 0u]);
    }
    if (row == 2u) {
        return tr(start[v->startup_screen < 4u ? v->startup_screen : 1u]);
    }
    if (row == 3u) {
        return tr(sleep[v->sleep_mode < 4u ? v->sleep_mode : 0u]);
    }
    if (row == 4u) {
        return i18n_language_name(v->language);
    }
    if (row == 5u) {
        return tr(STR_BOOT_EXPORT_ACTION);
    }
    return v->version ? v->version : "";
}

static void settings_level_bar(uint16_t x, uint16_t y, uint16_t w, uint8_t level, uint8_t count, uint16_t accent) {
    uint16_t seg = (uint16_t)((w - (count - 1u) * 2u) / count);
    for (uint8_t i = 0; i < count; ++i) {
        uint16_t sx = (uint16_t)(x + i * (seg + 2u));
        lcd_rect(sx, y, seg, 4, i <= level ? accent : TH_LINE_SOFT);
    }
}

enum {
    SET_ROWS = 7,
    SET_ROW_H = 24,
    SET_LIST_Y = 30,
    SET_VALUE_X = 168,
    SET_VALUE_W = 132,
};

void scr_settings(const scr_settings_view_t *v) {
    static const str_id_t labels[SET_ROWS] = {STR_SET_BEEP, STR_SET_DISPLAY, STR_SET_START, STR_SET_SLEEP,
                                              STR_SET_LANGUAGE, STR_SET_BOOTLOADER, STR_SET_INFO};
    uint16_t accent = TH_ACCENT_SET;

    scr_fill_background();
    lcd_rect(0, 0, LCD_WIDTH, TH_HEADER_H, TH_BG_DEEP);
    lcd_rect(0, (uint16_t)(TH_HEADER_H - 1u), LCD_WIDTH, 1, TH_LINE);
    lcd_rect(0, 0, 4, (uint16_t)(TH_HEADER_H - 1u), accent);
    lcd_utf8_transparent(12, 3, TH_FONT_BOLD, tr(STR_SETTINGS), TH_TEXT);
    (void)draw_status_right(&v->status, 5, 316, TH_BG_DEEP);

    th_panel(6, (uint16_t)(SET_LIST_Y - 3u), 308, (uint16_t)(SET_ROWS * SET_ROW_H + 6u), accent, 0);
    for (uint8_t row = 0; row < SET_ROWS; ++row) {
        uint16_t y = (uint16_t)(SET_LIST_Y + row * SET_ROW_H);
        uint8_t selectable = row < SET_ROWS - 1u;
        uint8_t selected = selectable && v->selected == row;
        uint16_t bg = selected ? TH_PANEL_HI : TH_PANEL;
        const char *value = settings_value(v, row);
        uint16_t value_color = selectable ? (selected ? accent : TH_TEXT) : TH_MUTED;

        if (selected) {
            lcd_rect(8, y, 304, (uint16_t)(SET_ROW_H - 1u), bg);
            lcd_rect(8, y, 3, (uint16_t)(SET_ROW_H - 1u), accent);
        }
        if (row) {
            lcd_hline_dotted(16, (uint16_t)(y - 1u), 290, TH_LINE_SOFT, 2);
        }
        // index number, label with leader dots
        {
            char idx[3] = {(char)('0' + (row + 1u) / 10u), (char)('0' + (row + 1u) % 10u), 0};
            lcd_utf8_transparent(16, (uint16_t)(y + 6u), TH_FONT_LABEL, idx, selected ? accent : TH_DIM);
        }
        th_label_leader(36, (uint16_t)(y + 6u), (uint16_t)(SET_VALUE_X - 44u), tr(labels[row]),
                        selected ? TH_TEXT : TH_MUTED);

        if (row == 0u || row == 1u) {
            uint8_t level = row == 0u ? v->beep_level : v->brightness_level;
            settings_level_bar(SET_VALUE_X, (uint16_t)(y + 10u), 46, level, 5,
                               (row == 0u && !level) ? TH_LINE : accent);
            lcd_utf8_align((uint16_t)(SET_VALUE_X + 50u), (uint16_t)(y + 3u), (uint16_t)(SET_VALUE_W - 50u),
                           TH_FONT_BOLD, value, value_color, bg, LCD_ALIGN_RIGHT, 0);
        } else if (row == SET_ROWS - 1u) {
            char ver[32];
            text_copy(ver, value, sizeof(ver));
            if (v->hw_target) {
                text_append(ver, "  ", sizeof(ver));
                text_append(ver, v->hw_target, sizeof(ver));
            }
            lcd_utf8_align(SET_VALUE_X - 30u, (uint16_t)(y + 6u), (uint16_t)(SET_VALUE_W + 30u), TH_FONT_LABEL, ver,
                           value_color, bg, LCD_ALIGN_RIGHT, 0);
        } else {
            const font_t *vf = lcd_utf8_width(TH_FONT_BOLD, value) <= SET_VALUE_W ? TH_FONT_BOLD : TH_FONT_LABEL;
            lcd_utf8_align(SET_VALUE_X, (uint16_t)(y + (vf == TH_FONT_BOLD ? 3u : 6u)), SET_VALUE_W, vf, value,
                           value_color, bg, LCD_ALIGN_RIGHT, 0);
        }
        if (selected && row != 5u) {
            lcd_utf8_transparent((uint16_t)(SET_VALUE_X - 12u), (uint16_t)(y + 6u), TH_FONT_LABEL, "◄", accent);
            lcd_utf8_transparent(304, (uint16_t)(y + 6u), TH_FONT_LABEL, "►", accent);
        }
    }
    lcd_utf8_align(0, 222, LCD_WIDTH, TH_FONT_LABEL, tr(STR_HINT_SETTINGS), TH_DIM, TH_BG, LCD_ALIGN_CENTER, 0);
}

// ---------------------------------------------------------------------------
// overlays
// ---------------------------------------------------------------------------


void scr_fw_overlay(const scr_fw_view_t *v) {
    uint16_t x = 40;
    uint16_t y = 76;
    uint16_t w = 240;
    uint16_t h = 88;
    uint8_t error = v->state == FW_UPDATE_STATE_ERROR;
    uint16_t accent = error ? TH_RED : TH_GREEN;
    const char *status;
    char line[24];

    if (v->state == FW_UPDATE_STATE_IDLE) {
        return;
    }
    if (v->state == FW_UPDATE_STATE_STAGING) {
        status = tr(STR_FW_RECEIVING);
    } else if (v->state == FW_UPDATE_STATE_READY) {
        status = tr(STR_FW_READY);
    } else if (v->state == FW_UPDATE_STATE_APPLYING) {
        status = tr(STR_FW_FLASHING);
    } else if (v->error == FW_UPDATE_ERR_VECTOR) {
        status = tr(STR_FW_NOT_FIRMWARE);
    } else if (v->error == FW_UPDATE_ERR_RANGE) {
        status = tr(STR_FW_TOO_LARGE);
    } else {
        status = tr(STR_FW_ERROR);
    }

    th_dialog(x, y, w, h, tr(STR_FW_UPDATE), accent);
    lcd_utf8_align(x, (uint16_t)(y + 30u), w, TH_FONT_BOLD, status, error ? TH_RED : TH_TEXT, TH_PANEL,
                   LCD_ALIGN_CENTER, 0);
    text_u32(line, v->kbytes);
    text_append(line, " KB", sizeof(line));
    lcd_utf8_align(x, (uint16_t)(y + 56u), w, TH_FONT_BODY, line, TH_MUTED, TH_PANEL, LCD_ALIGN_CENTER, 0);
    if (!error) {
        // activity bar
        lcd_rect((uint16_t)(x + 20u), (uint16_t)(y + h - 10u), (uint16_t)(w - 40u), 3, TH_LINE_SOFT);
        lcd_rect((uint16_t)(x + 20u), (uint16_t)(y + h - 10u),
                 (uint16_t)(v->state == FW_UPDATE_STATE_STAGING ? (w - 40u) / 2u : (w - 40u)), 3, accent);
    }
}

void scr_boot_export_overlay(const scr_boot_export_view_t *v) {
    static const str_id_t results[7] = {STR_BOOT_OK, STR_BOOT_BUSY, STR_BOOT_PROTECTED, STR_BOOT_INVALID,
                                        STR_BOOT_STORAGE_ERROR, STR_BOOT_NO_SPACE, STR_BOOT_VERIFY_ERROR};
    uint16_t x = 24;
    uint16_t y = 64;
    uint16_t w = 272;
    uint16_t h = 112;
    uint8_t error = v->state == 3u && v->result != 0u;
    uint16_t accent = error ? TH_RED : (v->state == 3u ? TH_GREEN : TH_ACCENT_SET);

    if (!v->state) {
        return;
    }
    th_dialog(x, y, w, h, tr(STR_BOOT_EXPORT_TITLE), accent);
    if (v->state == 1u) {
        lcd_utf8_align(x, (uint16_t)(y + 30u), w, TH_FONT_LABEL, tr(STR_BOOT_EJECT_FIRST), TH_TEXT, TH_PANEL,
                       LCD_ALIGN_CENTER, 0);
        lcd_utf8_align(x, (uint16_t)(y + 48u), w, TH_FONT_LABEL, tr(STR_BOOT_REPLACES), TH_MUTED, TH_PANEL,
                       LCD_ALIGN_CENTER, 0);
        lcd_hline_dotted((uint16_t)(x + 16u), (uint16_t)(y + 72u), (uint16_t)(w - 32u), TH_LINE, 2);
        th_text_fit((uint16_t)(x + 4u), (uint16_t)(y + 82u), (uint16_t)(w - 8u), TH_FONT_BOLD, tr(STR_BOOT_CONFIRM_KEYS),
                    accent, TH_PANEL, LCD_ALIGN_CENTER);
    } else if (v->state == 2u) {
        char pct[6];
        uint8_t p = v->percent > 100u ? 100u : v->percent;
        uint8_t n = 0;
        if (p >= 100u) {
            pct[n++] = '1';
        }
        if (p >= 10u) {
            pct[n++] = (char)('0' + (p / 10u) % 10u);
        }
        pct[n++] = (char)('0' + p % 10u);
        pct[n++] = '%';
        pct[n] = 0;
        lcd_utf8_align(x, (uint16_t)(y + 30u), w, TH_FONT_TITLE, pct, TH_TEXT, TH_PANEL, LCD_ALIGN_CENTER, 0);
        lcd_rect((uint16_t)(x + 20u), (uint16_t)(y + 64u), (uint16_t)(w - 40u), 4, TH_LINE_SOFT);
        lcd_rect((uint16_t)(x + 20u), (uint16_t)(y + 64u), (uint16_t)((uint32_t)(w - 40u) * p / 100u), 4, accent);
        lcd_utf8_align(x, (uint16_t)(y + 80u), w, TH_FONT_LABEL, tr(STR_BOOT_READING), TH_MUTED, TH_PANEL,
                       LCD_ALIGN_CENTER, 0);
    } else {
        th_text_fit((uint16_t)(x + 4u), (uint16_t)(y + 36u), (uint16_t)(w - 8u), TH_FONT_BOLD,
                    tr(results[v->result < 7u ? v->result : 4u]), error ? TH_RED : TH_TEXT, TH_PANEL, LCD_ALIGN_CENTER);
        if (!error && v->file_name) {
            lcd_utf8_align(x, (uint16_t)(y + 66u), w, TH_FONT_BODY, v->file_name, TH_MUTED, TH_PANEL,
                           LCD_ALIGN_CENTER, 0);
        }
    }
}

void scr_screenshot_overlay(uint8_t state, uint8_t title) {
    static const str_id_t texts[4] = {STR_SS_SAVING, STR_SS_SAVED, STR_SS_ERROR, STR_LOG_RECORDING};
    static const uint16_t accents[4] = {TH_MUTED, TH_GREEN, TH_RED, TH_RED};
    uint16_t x = 60;
    uint16_t y = 90;
    uint16_t w = 200;
    uint16_t h = 60;
    const char *text;

    state = state < 4u ? state : 2u;
    text = tr(texts[state]);
    th_dialog(x, y, w, h, tr(title ? STR_DATA_LOG : STR_SCREENSHOT), accents[state]);
    lcd_utf8_align(x, (uint16_t)(y + 30u), w, TH_FONT_BOLD, text, TH_TEXT, TH_PANEL, LCD_ALIGN_CENTER, 0);
}
