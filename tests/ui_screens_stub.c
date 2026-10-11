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
void scr_screenshot_overlay(uint8_t state) { (void)state; }
void scr_fill_background(void) {}
