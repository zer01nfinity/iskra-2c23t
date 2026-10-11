#pragma once

// Engineering-panel theme shared by the redesigned (non-oscilloscope) screens:
// dark slate background, thin 1px frames with corner ticks, uppercase monospace
// labels, amber/cyan/violet accents per instrument.

#include "display.h"
#include "fonts_gen.h"

#include <stdint.h>

// ---- palette (RGB565) ----
#define TH_BG        RGB565(9, 11, 15)
#define TH_BG_DEEP   RGB565(4, 6, 9)
#define TH_PANEL     RGB565(17, 21, 27)
#define TH_PANEL_HI  RGB565(26, 32, 40)
#define TH_LINE      RGB565(48, 58, 70)
#define TH_LINE_SOFT RGB565(30, 37, 46)
#define TH_TEXT      RGB565(232, 236, 241)
#define TH_MUTED     RGB565(139, 151, 165)
#define TH_DIM       RGB565(78, 88, 100)
#define TH_AMBER     RGB565(255, 176, 0)
#define TH_CYAN      RGB565(47, 211, 230)
#define TH_VIOLET    RGB565(179, 136, 255)
#define TH_ORANGE    RGB565(255, 122, 69)
#define TH_GREEN     RGB565(61, 220, 132)
#define TH_RED       RGB565(255, 77, 77)
#define TH_YELLOW    RGB565(255, 214, 10)

// per-instrument accents
#define TH_ACCENT_DMM   TH_AMBER
#define TH_ACCENT_SCOPE TH_CYAN
#define TH_ACCENT_GEN   TH_VIOLET
#define TH_ACCENT_SET   TH_ORANGE

// ---- fonts ----
#define TH_FONT_LABEL  (&font_s)    // 7x13 bold — small uppercase labels
#define TH_FONT_BODY   (&font_m)    // 9x17 regular
#define TH_FONT_BOLD   (&font_mb)   // 9x18 bold
#define TH_FONT_TITLE  (&font_l)    // 13x25 bold
#define TH_FONT_DIGITS (&font_xl)   // 24x36 bold, digits + units

// ---- layout ----
enum {
    TH_HEADER_H = 24,
    TH_SOFT_Y = 200,
    TH_SOFT_H = 40,
    TH_CHIP_X = 6,
    TH_CHIP_W = 74,
    TH_CHIP_GAP = 4,
    TH_CHIP_H = 38,
};

typedef enum {
    TH_CHIP_NORMAL,
    TH_CHIP_ACTIVE,
    TH_CHIP_DISABLED,
} th_chip_state_t;

// Filled panel with a 1px frame and short corner ticks in the accent colour.
void th_panel(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t accent, uint8_t highlighted);
// Corner ticks only (no fill/frame).
void th_corner_ticks(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color, uint8_t len);
// Small uppercase label (font_s).
void th_label(uint16_t x, uint16_t y, const char *text, uint16_t color);
// Label followed by a dotted leader line up to x + w.
void th_label_leader(uint16_t x, uint16_t y, uint16_t w, const char *text, uint16_t color);
// Softkey/parameter chip: small label on top, value below.
void th_chip(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const char *label, const char *value,
             uint16_t accent, th_chip_state_t state);
// Round-ish status LED with optional caption to the right.
void th_led(uint16_t x, uint16_t y, uint8_t on, uint16_t color, const char *caption);
// Battery glyph + percentage text drawn right-aligned ending at `right`.
void th_battery(uint16_t right, uint16_t y, uint8_t pct, uint8_t charging, uint8_t low, uint8_t blink_on,
                uint16_t bg);
// Small framed tag such as "GEN" / "FM" (returns width used).
uint16_t th_tag(uint16_t x, uint16_t y, const char *text, uint16_t color, uint16_t bg);
uint16_t th_tag_width(const char *text);
// Engineering graticule (dotted grid) inside a framed box.
void th_graticule(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t divx, uint8_t divy, uint16_t bg);
// Modal dialog frame with title bar.
void th_dialog(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const char *title, uint16_t accent);
// Text that uses `font` when it fits into w, otherwise falls back to the small label font.
void th_text_fit(uint16_t x, uint16_t y, uint16_t w, const font_t *font, const char *text, uint16_t color,
                 uint16_t bg, lcd_align_t align);
// Horizontal separator line.
void th_hline(uint16_t x, uint16_t y, uint16_t w, uint16_t color);
// Segmented tab strip (used in headers): items[count], selected index.
void th_tabs(uint16_t x, uint16_t y, const char *const *items, uint8_t count, uint8_t selected,
             uint16_t accent, uint16_t bg);
