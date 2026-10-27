// Host-test stubs for the redesigned screens: the regression tests exercise
// ui.c state machines, not pixels, so every drawing entry point is a no-op.
#include "../src/ui_screens.h"

void scr_header(const scr_status_t *status, const char *title, uint16_t accent) { (void)status; (void)title; (void)accent; }
void scr_header_status_only(const scr_status_t *status) { (void)status; }
void scr_micro_status(const scr_status_t *status, const char *title, uint16_t accent) { (void)status; (void)title; (void)accent; }
void scr_dmm(const scr_dmm_view_t *v) { (void)v; }
void scr_dmm_panel(const scr_dmm_view_t *v) { (void)v; }
void scr_dmm_softkeys(const scr_dmm_view_t *v) { (void)v; }
void scr_gen(const scr_gen_view_t *v) { (void)v; }
void scr_gen_preview(const scr_gen_view_t *v) { (void)v; }
void scr_gen_params(const scr_gen_view_t *v) { (void)v; }
void scr_gen_sweep_menu(const scr_gen_view_t *v) { (void)v; }
void scr_menu(const scr_menu_view_t *v) { (void)v; }
void scr_settings(const scr_settings_view_t *v) { (void)v; }
void scr_fw_overlay(const scr_fw_view_t *v) { (void)v; }
void scr_boot_export_overlay(const scr_boot_export_view_t *v) { (void)v; }
void scr_screenshot_overlay(uint8_t state, uint8_t title) { (void)state; (void)title; }
void scr_fill_background(void) {}

// UTF-8 text used by the oscilloscope menus outside English.
#include "../src/display.h"
#include "../src/fonts_gen.h"
const font_t font_s;
const font_t font_mb;
void lcd_utf8(uint16_t x, uint16_t y, const font_t *font, const char *text, uint16_t fg, uint16_t bg) {
    (void)x; (void)y; (void)font; (void)text; (void)fg; (void)bg;
}
void lcd_utf8_align(uint16_t x, uint16_t y, uint16_t w, const font_t *font, const char *text,
                    uint16_t fg, uint16_t bg, lcd_align_t align, uint8_t opaque) {
    (void)x; (void)y; (void)w; (void)font; (void)text; (void)fg; (void)bg; (void)align; (void)opaque;
}
