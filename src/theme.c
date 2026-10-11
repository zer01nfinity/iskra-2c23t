#include "theme.h"

void th_text_fit(uint16_t x, uint16_t y, uint16_t w, const font_t *font, const char *text, uint16_t color,
                 uint16_t bg, lcd_align_t align) {
    if (lcd_utf8_width(font, text) > w && font != TH_FONT_LABEL) {
        y = (uint16_t)(y + (font->height - TH_FONT_LABEL->height) / 2u);
        font = TH_FONT_LABEL;
    }
    lcd_utf8_align(x, y, w, font, text, color, bg, align, 0);
}

void th_hline(uint16_t x, uint16_t y, uint16_t w, uint16_t color) {
    lcd_rect(x, y, w, 1, color);
}

void th_corner_ticks(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color, uint8_t len) {
    uint16_t x1 = (uint16_t)(x + w - 1u);
    uint16_t y1 = (uint16_t)(y + h - 1u);
    lcd_rect(x, y, len, 1, color);
    lcd_rect(x, y, 1, len, color);
    lcd_rect((uint16_t)(x1 - len + 1u), y, len, 1, color);
    lcd_rect(x1, y, 1, len, color);
    lcd_rect(x, y1, len, 1, color);
    lcd_rect(x, (uint16_t)(y1 - len + 1u), 1, len, color);
    lcd_rect((uint16_t)(x1 - len + 1u), y1, len, 1, color);
    lcd_rect(x1, (uint16_t)(y1 - len + 1u), 1, len, color);
}

void th_panel(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t accent, uint8_t highlighted) {
    lcd_rect(x, y, w, h, highlighted ? TH_PANEL_HI : TH_PANEL);
    lcd_frame(x, y, w, h, highlighted ? accent : TH_LINE);
    th_corner_ticks(x, y, w, h, accent, 6);
}

void th_label(uint16_t x, uint16_t y, const char *text, uint16_t color) {
    lcd_utf8_transparent(x, y, TH_FONT_LABEL, text, color);
}

void th_label_leader(uint16_t x, uint16_t y, uint16_t w, const char *text, uint16_t color) {
    uint16_t tw = lcd_utf8_width(TH_FONT_LABEL, text);
    th_label(x, y, text, color);
    if (tw + 8u < w) {
        lcd_hline_dotted((uint16_t)(x + tw + 5u), (uint16_t)(y + TH_FONT_LABEL->height / 2u + 1u),
                         (uint16_t)(w - tw - 5u), TH_LINE, 3);
    }
}

void th_chip(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const char *label, const char *value,
             uint16_t accent, th_chip_state_t state) {
    uint16_t bg;
    uint16_t label_color;
    uint16_t value_color;
    uint16_t frame;

    if (state == TH_CHIP_ACTIVE) {
        bg = accent;
        label_color = TH_BG_DEEP;
        value_color = TH_BG_DEEP;
        frame = accent;
    } else if (state == TH_CHIP_DISABLED) {
        bg = TH_BG;
        label_color = TH_DIM;
        value_color = TH_DIM;
        frame = TH_LINE_SOFT;
    } else {
        bg = TH_PANEL;
        label_color = TH_MUTED;
        value_color = TH_TEXT;
        frame = TH_LINE;
    }

    lcd_rect(x, y, w, h, bg);
    lcd_frame(x, y, w, h, frame);
    if (state != TH_CHIP_ACTIVE) {
        lcd_rect(x, y, w, 2, state == TH_CHIP_DISABLED ? TH_LINE_SOFT : accent);
    }
    if (label && label[0]) {
        lcd_utf8_align((uint16_t)(x + 2u), (uint16_t)(y + 3u), (uint16_t)(w - 4u), TH_FONT_LABEL, label,
                       label_color, bg, LCD_ALIGN_CENTER, 0);
    }
    if (value && value[0]) {
        const font_t *f = lcd_utf8_width(TH_FONT_BOLD, value) <= (uint16_t)(w - 4u) ? TH_FONT_BOLD : TH_FONT_LABEL;
        uint16_t vy = (uint16_t)(y + h - f->height - 2u);
        lcd_utf8_align((uint16_t)(x + 2u), vy, (uint16_t)(w - 4u), f, value, value_color, bg,
                       LCD_ALIGN_CENTER, 0);
    }
}

void th_led(uint16_t x, uint16_t y, uint8_t on, uint16_t color, const char *caption) {
    uint16_t fill = on ? color : TH_PANEL_HI;
    uint16_t rim = on ? color : TH_LINE;
    lcd_rect((uint16_t)(x + 1u), y, 6, 8, fill);
    lcd_rect(x, (uint16_t)(y + 1u), 8, 6, fill);
    lcd_rect((uint16_t)(x + 1u), (uint16_t)(y - 1u), 6, 1, rim);
    lcd_rect((uint16_t)(x + 1u), (uint16_t)(y + 8u), 6, 1, rim);
    lcd_rect((uint16_t)(x - 1u), (uint16_t)(y + 1u), 1, 6, rim);
    lcd_rect((uint16_t)(x + 8u), (uint16_t)(y + 1u), 1, 6, rim);
    if (on) {
        lcd_rect((uint16_t)(x + 2u), (uint16_t)(y + 1u), 2, 2, lcd_blend(color, TH_TEXT, 150));
    }
    if (caption && caption[0]) {
        th_label((uint16_t)(x + 13u), (uint16_t)(y - 2u), caption, on ? color : TH_MUTED);
    }
}

void th_battery(uint16_t right, uint16_t y, uint8_t pct, uint8_t charging, uint8_t low, uint8_t blink_on,
                uint16_t bg) {
    char text[5];
    uint16_t frame = low ? (blink_on ? TH_RED : TH_DIM) : TH_MUTED;
    uint16_t fill = low ? TH_RED : (pct >= 95u ? TH_GREEN : TH_TEXT);
    uint16_t bw = 20;
    uint16_t bx = (uint16_t)(right - bw - 2u);
    uint16_t inner = (uint16_t)((uint32_t)pct * (bw - 4u) / 100u);
    uint8_t n = 0;

    if (pct >= 100u) {
        text[n++] = '1';
        text[n++] = '0';
        text[n++] = '0';
    } else {
        if (pct >= 10u) {
            text[n++] = (char)('0' + pct / 10u);
        }
        text[n++] = (char)('0' + pct % 10u);
    }
    text[n++] = '%';
    text[n] = 0;

    lcd_frame(bx, y, bw, 10, frame);
    lcd_rect((uint16_t)(bx + bw), (uint16_t)(y + 3u), 2, 4, frame);
    if (inner && (!low || blink_on)) {
        lcd_rect((uint16_t)(bx + 2u), (uint16_t)(y + 2u), inner, 6, fill);
    }
    if (charging) {
        // small bolt
        lcd_line((int16_t)(bx + bw / 2u + 1), (int16_t)(y + 1), (int16_t)(bx + bw / 2u - 2), (int16_t)(y + 5),
                 TH_BG_DEEP);
        lcd_line((int16_t)(bx + bw / 2u - 2), (int16_t)(y + 5), (int16_t)(bx + bw / 2u + 2), (int16_t)(y + 5),
                 TH_BG_DEEP);
        lcd_line((int16_t)(bx + bw / 2u + 2), (int16_t)(y + 5), (int16_t)(bx + bw / 2u - 1), (int16_t)(y + 9),
                 TH_BG_DEEP);
    }
    lcd_utf8_align((uint16_t)(bx - 34u), (uint16_t)(y - 2u), 32, TH_FONT_LABEL, text,
                   low ? TH_RED : TH_MUTED, bg, LCD_ALIGN_RIGHT, 0);
}

uint16_t th_tag_width(const char *text) {
    return (uint16_t)(lcd_utf8_width(TH_FONT_LABEL, text) + 8u);
}

uint16_t th_tag(uint16_t x, uint16_t y, const char *text, uint16_t color, uint16_t bg) {
    uint16_t w = th_tag_width(text);
    lcd_rect(x, y, w, 14, bg);
    lcd_frame(x, y, w, 14, color);
    lcd_utf8_align((uint16_t)(x + 1u), (uint16_t)(y + 1u), (uint16_t)(w - 2u), TH_FONT_LABEL, text, color, bg,
                   LCD_ALIGN_CENTER, 0);
    return w;
}

void th_graticule(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t divx, uint8_t divy, uint16_t bg) {
    lcd_rect(x, y, w, h, bg);
    lcd_frame(x, y, w, h, TH_LINE);
    for (uint8_t i = 1; i < divx; ++i) {
        uint16_t gx = (uint16_t)(x + (uint32_t)w * i / divx);
        for (uint16_t gy = (uint16_t)(y + 2u); gy < (uint16_t)(y + h - 1u); gy = (uint16_t)(gy + 3u)) {
            lcd_rect(gx, gy, 1, 1, TH_LINE_SOFT);
        }
    }
    for (uint8_t i = 1; i < divy; ++i) {
        uint16_t gy = (uint16_t)(y + (uint32_t)h * i / divy);
        lcd_hline_dotted((uint16_t)(x + 2u), gy, (uint16_t)(w - 3u), TH_LINE_SOFT, 3);
    }
    // centre axes a little stronger
    lcd_hline_dotted((uint16_t)(x + 2u), (uint16_t)(y + h / 2u), (uint16_t)(w - 3u), TH_LINE, 2);
    th_corner_ticks(x, y, w, h, TH_MUTED, 5);
}

void th_dialog(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const char *title, uint16_t accent) {
    lcd_rect(x, y, w, h, TH_PANEL);
    lcd_frame(x, y, w, h, accent);
    lcd_rect(x, y, w, 18, TH_PANEL_HI);
    lcd_rect(x, (uint16_t)(y + 18u), w, 1, accent);
    lcd_rect(x, y, 4, 18, accent);
    lcd_utf8_transparent((uint16_t)(x + 10u), (uint16_t)(y + 3u), TH_FONT_LABEL, title, TH_TEXT);
    th_corner_ticks(x, y, w, h, TH_TEXT, 5);
}

void th_tabs(uint16_t x, uint16_t y, const char *const *items, uint8_t count, uint8_t selected,
             uint16_t accent, uint16_t bg) {
    uint16_t tab_w = 34;
    uint16_t tab_h = 15;
    for (uint8_t i = 0; i < count; ++i) {
        uint16_t tx = (uint16_t)(x + i * (tab_w + 2u));
        uint8_t sel = i == selected;
        lcd_rect(tx, y, tab_w, tab_h, sel ? accent : bg);
        lcd_frame(tx, y, tab_w, tab_h, sel ? accent : TH_LINE);
        lcd_utf8_align(tx, (uint16_t)(y + 1u), tab_w, TH_FONT_LABEL, items[i], sel ? TH_BG_DEEP : TH_MUTED,
                       sel ? accent : bg, LCD_ALIGN_CENTER, 0);
    }
}
