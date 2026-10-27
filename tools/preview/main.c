// Host preview: renders the redesigned screens with the real drawing code
// into PPM files (tools/preview/out/*.ppm), converted to PNG by the Makefile.
#include "display.h"
#include "fw_update.h"
#include "i18n.h"
#include "settings.h"
#include "siggen.h"
#include "theme.h"
#include "ui_screens.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int16_t sine_preview(uint16_t point, uint16_t width, int16_t center, int16_t amp) {
    // three cycles of a sine using a small table-free approximation
    double t = (double)point / (double)width * 3.0 * 6.283185307;
    double s = 0.0;
    double term = t;
    // Taylor is bad at large t; use range reduction
    while (t > 3.14159265) {
        t -= 6.283185307;
    }
    term = t;
    s = term;
    term *= -t * t / 6.0; s += term;
    term *= -t * t / 20.0; s += term;
    term *= -t * t / 42.0; s += term;
    term *= -t * t / 72.0; s += term;
    return (int16_t)(center - (int16_t)(s * amp));
}

static int16_t square_preview(uint16_t point, uint16_t width, int16_t center, int16_t amp) {
    uint32_t phase = (uint32_t)point * 3u * 256u / (width ? width : 1u);
    return (uint8_t)phase < 96u ? (int16_t)(center - amp) : (int16_t)(center + amp);
}

typedef struct {
    const char *name;
    void (*draw)(void *);
    void *ctx;
} scene_t;

static void draw_dmm_scene(void *ctx) { scr_dmm((const scr_dmm_view_t *)ctx); }
static void draw_gen_scene(void *ctx) { scr_gen((const scr_gen_view_t *)ctx); }
static void draw_menu_scene(void *ctx) { scr_menu((const scr_menu_view_t *)ctx); }
static void draw_settings_scene(void *ctx) { scr_settings((const scr_settings_view_t *)ctx); }
static void draw_fw_scene(void *ctx) {
    scr_dmm((const scr_dmm_view_t *)ctx);
    scr_fw_view_t fw = {FW_UPDATE_STATE_STAGING, 0, 96};
    scr_fw_overlay(&fw);
}
static void draw_boot_scene(void *ctx) {
    scr_settings((const scr_settings_view_t *)ctx);
    scr_boot_export_view_t b = {1, 0, 0, "boot_hw4.bin"};
    scr_boot_export_overlay(&b);
}
static void draw_ss_scene(void *ctx) {
    scr_gen((const scr_gen_view_t *)ctx);
    scr_screenshot_overlay(1, 0);
}

static void save_ppm(const char *path) {
    const uint16_t *fb = lcd_framebuffer();
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        exit(1);
    }
    fprintf(f, "P6\n%u %u\n255\n", LCD_WIDTH, LCD_HEIGHT);
    for (uint32_t i = 0; i < (uint32_t)LCD_WIDTH * LCD_HEIGHT; ++i) {
        uint16_t p = fb[i];
        unsigned char rgb[3] = {
            (unsigned char)(((p >> 11) & 0x1F) * 255 / 31),
            (unsigned char)(((p >> 5) & 0x3F) * 255 / 63),
            (unsigned char)((p & 0x1F) * 255 / 31),
        };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void render(const char *dir, const char *name, void (*draw)(void *), void *ctx) {
    char path[256];
    lcd_render((lcd_render_fn_t)draw, ctx);
    snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    save_ppm(path);
    printf("wrote %s\n", path);
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "out";
    scr_status_t status = {SCR_MODE_DMM, 73, 0, 0, 1, 1, 1, 0, 0, 0};

    lcd_init();

    for (uint8_t lang = 0; lang < LANG_COUNT; ++lang) {
        char name[64];
        const char *suffix = lang == LANG_UK ? "uk" : "en";
        i18n_set_language(lang);

        {
            scr_dmm_view_t v = {0};
            v.status = status;
            v.status.mode = SCR_MODE_DMM;
            v.chrome = 1;
            v.show_softkeys = 1;
            v.mode = 1;
            v.value = "12.345";
            v.unit = "V";
            v.auto_range = 1;
            v.stats_valid = 1;
            v.stat_min = "12.301";
            v.stat_avg = "12.344";
            v.stat_max = "12.398";
            v.stat_count = 214;
            v.stat_unit = "V";
            v.range_lockable = 1;
            snprintf(name, sizeof(name), "dmm_dcv_%s", suffix);
            render(dir, name, draw_dmm_scene, &v);

            v.chrome = 0;
            v.mode = 3;
            v.value = "1.204";
            v.unit = "KOHM";
            v.hold = 1;
            v.rel = 1;
            v.rel_ref = "1.000 kΩ";
            v.auto_range = 0;
            snprintf(name, sizeof(name), "dmm_res_hold_%s", suffix);
            render(dir, name, draw_dmm_scene, &v);

            v.chrome = 1;
            v.mode = 2;
            v.value = "231.8";
            v.unit = "V";
            v.hold = 0;
            v.rel = 0;
            v.alert = SCR_ALERT_DANGER_V;
            v.stats_valid = 0;
            snprintf(name, sizeof(name), "dmm_acv_danger_%s", suffix);
            render(dir, name, draw_dmm_scene, &v);

            {
                scr_dmm_view_t r = v;
                r.alert = SCR_ALERT_NONE;
                r.mode = 1; r.value = "OL"; r.unit = "V"; r.range_locked = 1; r.range_lockable = 0;
                r.stats_valid = 1; r.stat_min = "1.204"; r.stat_avg = "4.870"; r.stat_max = "9.998";
                snprintf(name, sizeof(name), "dmm_range_ol_%s", suffix);
                render(dir, name, draw_dmm_scene, &r);
                r.mode = 2; r.value = "230.4"; r.range_locked = 0; r.range_lockable = 1;
                r.alert = SCR_ALERT_DANGER_V; r.db_valid = 1; r.dbv = "+47.25"; r.dbu = "+49.47";
                snprintf(name, sizeof(name), "dmm_acv_db_%s", suffix);
                render(dir, name, draw_dmm_scene, &r);
                r.alert = SCR_ALERT_NONE; r.db_valid = 0; r.range_lockable = 0;
                r.mode = 4; r.value = "0.312"; r.unit = "V"; r.diode_class = 2; r.stats_valid = 0;
                snprintf(name, sizeof(name), "dmm_diode_%s", suffix);
                render(dir, name, draw_dmm_scene, &r);
                r.value = "0.012"; r.diode_class = 1; r.continuity = 1;
                snprintf(name, sizeof(name), "dmm_continuity_%s", suffix);
                render(dir, name, draw_dmm_scene, &r);
            }
            v.mode = 6;
            v.value = "OPEN";
            v.unit = "";
            v.alert = SCR_ALERT_NONE;
            snprintf(name, sizeof(name), "dmm_live_open_%s", suffix);
            render(dir, name, draw_dmm_scene, &v);

            v.mode = 11;
            v.value = "0.0000";
            v.unit = "MA";
            v.alert = SCR_ALERT_USE_LO_JACK;
            snprintf(name, sizeof(name), "fw_update_%s", suffix);
            render(dir, name, draw_fw_scene, &v);
        }
        {
            scr_gen_view_t g = {0};
            g.status = status;
            g.status.mode = SCR_MODE_GEN;
            g.chrome = 1;
            g.show_softkeys = 1;
            g.wave = SIGGEN_WAVE_SINE;
            g.running = 1;
            g.param = 1;
            g.edit_pos = 2;
            memcpy(g.freq_digits, "1000", 5);
            g.freq_unit = 0;
            g.duty_enabled = 0;
            memcpy(g.duty_digits, "050", 4);
            memcpy(g.amp_digits, "33", 3);
            g.preview = sine_preview;
            snprintf(name, sizeof(name), "gen_sine_%s", suffix);
            render(dir, name, draw_gen_scene, &g);

            g.chrome = 0;
            g.wave = SIGGEN_WAVE_SQUARE;
            g.running = 0;
            g.param = 2;
            g.edit_pos = 1;
            g.duty_enabled = 1;
            g.preview = square_preview;
            snprintf(name, sizeof(name), "gen_square_off_%s", suffix);
            render(dir, name, draw_gen_scene, &g);

            g.chrome = 1;
            g.running = 1;
            g.sweep_menu = 1;
            g.sweep_row = 2;
            g.sweep_edit = 1;
            g.sweep_edit_index = 1;
            g.sweep_mode = 1;
            memcpy(g.sweep_ms, "1000", 5);
            memcpy(g.sweep_start, "0100", 5);
            memcpy(g.sweep_stop, "9999", 5);
            g.fm_mode = 0;
            memcpy(g.fm_freq, "0005", 5);
            snprintf(name, sizeof(name), "gen_sweep_menu_%s", suffix);
            render(dir, name, draw_gen_scene, &g);

            g.sweep_menu = 0;
            snprintf(name, sizeof(name), "screenshot_%s", suffix);
            render(dir, name, draw_ss_scene, &g);
        }
        {
            scr_menu_view_t m = {status, 2};
            snprintf(name, sizeof(name), "menu_%s", suffix);
            render(dir, name, draw_menu_scene, &m);
        }
        {
            scr_settings_view_t s = {0};
            s.status = status;
            s.selected = 4;
            s.beep_level = 3;
            s.brightness_level = 4;
            s.startup_screen = 1;
            s.sleep_mode = 1;
            s.language = lang;
            s.version = "v2026.10.1-u1";
            s.hw_target = "HW4.0";
            snprintf(name, sizeof(name), "settings_%s", suffix);
            render(dir, name, draw_settings_scene, &s);
            s.selected = 5;
            snprintf(name, sizeof(name), "boot_export_%s", suffix);
            render(dir, name, draw_boot_scene, &s);
        }
    }
    return 0;
}
