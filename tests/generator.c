#include "ui_unity.h"
#include "../src/fpga.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t tuning_word;
static uint32_t scope_span;
static unsigned timing_writes;
static unsigned buffer_writes;
static uint8_t output_buffer[FPGA_SAMPLE_COUNT];
static uint8_t file_load_ok;
static uint8_t available_files = 2;
static unsigned boot_exports;

void fpga_init_once(void) {}
uint8_t fpga_ready(void) { return 1; }
void fpga_write_generator_timing(uint32_t word) {
    tuning_word = word;
    ++timing_writes;
}
void fpga_write_scope_timing(uint32_t span) { scope_span = span; }
void fpga_write_signal_buffer(const uint8_t *data, uint16_t len) {
    assert(len == FPGA_SAMPLE_COUNT);
    memcpy(output_buffer, data, len);
    ++buffer_writes;
}
void delay_ms(uint32_t ms) { (void)ms; }
void dmm_pause(void) {}
void dmm_hw4_set_mode_gate(uint8_t active) { (void)active; }
void dmm_reenter(uint8_t mode) { (void)mode; }
void dmm_set_mode(uint8_t mode) { (void)mode; }
void settings_note(const settings_state_t *settings) { (void)settings; }
void settings_flush(void) {}
void board_buzzer_set_volume(uint8_t level) { (void)level; }
void board_backlight_set_level(uint8_t level) { (void)level; }
boot_export_result_t usb_msc_export_bootloader(const char *version,
                                               boot_export_progress_fn_t progress) {
    assert(!strcmp(version, FIRMWARE_VERSION_TEXT));
    ++boot_exports;
    progress(100);
    return BOOT_EXPORT_OK;
}

void scope_hw_configure_channels(uint8_t tb, uint8_t r0, uint8_t r1,
                                 uint8_t dc0, uint8_t dc1, uint16_t dac0, uint16_t dac1) {
    (void)r0; (void)r1; (void)dc0; (void)dc1; (void)dac0; (void)dac1;
    fpga_write_scope_timing(50000u + tb);
}
void scope_hw_arm(void) {}
void scope_hw_set_offsets(uint16_t ch1_dac, uint16_t ch2_dac) { (void)ch1_dac; (void)ch2_dac; }
uint8_t usb_msc_store_screenshot(void) { return 1; }
// The last file "saved" to the drive, rendered the way the FAT writer does.
static char stored_name[8];
static char stored[40000];
static unsigned stored_files;
static uint8_t store_ok = 1;
uint8_t usb_msc_saved_index(void) { return 1; }
uint8_t usb_msc_store_file(const char prefix[4], const char ext[3], uint32_t size, usb_msc_render_fn_t render) {
    if (!store_ok) return 0;
    assert(size < sizeof(stored));
    memcpy(stored_name, prefix, 4);
    memcpy(stored_name + 4, ext, 3);
    stored_name[7] = 0;
    for (uint32_t off = 0; off < size; off += 512u) {
        assert(render(off, (uint8_t *)stored + off, (uint16_t)(size - off < 512u ? size - off : 512u)));
    }
    stored[size] = 0;
    ++stored_files;
    return 1;
}
void scope_hw_slow_start(uint8_t timebase) { (void)timebase; }
void scope_hw_slow_stop(void) {}
uint8_t scope_hw_enabled(void) { return 1; }
uint8_t scope_hw_ready(void) { return 1; }
uint8_t scope_hw_capture(uint8_t *dst, uint16_t len, uint8_t tb) {
    (void)dst; (void)len; (void)tb; return 0;
}
uint8_t scope_hw_capture_point(uint8_t sample[2], uint8_t tb) {
    (void)sample; (void)tb; return 0;
}
uint8_t scope_hw_slow_snapshot(uint8_t *ch1, uint8_t *ch2, uint16_t max,
                               uint16_t *count, uint16_t *seq) {
    (void)ch1; (void)ch2; (void)max; (void)count; (void)seq; return 0;
}

uint8_t arb_file_count(void) { return available_files; }
uint8_t arb_scan_files(void) { return available_files != 0; }
uint16_t arb_file_sample_count(uint8_t index) { (void)index; return 3; }
uint8_t arb_load_file(uint8_t index, uint8_t *buffer, uint16_t max) {
    (void)index;
    assert(max >= 3);
    if (!file_load_ok) return 0;
    buffer[0] = 0; buffer[1] = 255; buffer[2] = 64;
    return 1;
}
const char *arb_file_name(uint8_t index) { (void)index; return "test"; }
uint8_t dmm_has_reading(void) { return 0; }
uint8_t dmm_value_is_numeric(void) { return 0; }
int32_t dmm_value_milli_units(void) { return 0; }
int32_t dmm_value_fixed_units(void) { return 0; }
const char *dmm_value_text(void) { return ""; }
const char *dmm_value_text_honest(void) { return ""; }
uint8_t dmm_diode_continuity_active(void) { return 0; }
const char *dmm_unit_text(void) { return ""; }
const char *dmm_status_text(void) { return ""; }
uint8_t dmm_reading_is_real(void) { return 0; }
void lcd_render(lcd_render_fn_t fn, void *ctx) { (void)fn; (void)ctx; }
void lcd_fill(uint16_t color) { (void)color; }
void lcd_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color) {
    (void)x; (void)y; (void)w; (void)h; (void)color;
}
void lcd_frame(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color) {
    (void)x; (void)y; (void)w; (void)h; (void)color;
}
void lcd_line(int16_t x, int16_t y, int16_t x1, int16_t y1, uint16_t color) {
    (void)x; (void)y; (void)x1; (void)y1; (void)color;
}
void lcd_text(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg, uint8_t scale) {
    (void)x; (void)y; (void)str; (void)fg; (void)bg; (void)scale;
}
void lcd_text_transparent(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint8_t scale) {
    (void)x; (void)y; (void)str; (void)fg; (void)scale;
}
void lcd_text_center(uint16_t x, uint16_t y, uint16_t w, const char *str, uint16_t fg, uint16_t bg, uint8_t scale) {
    (void)x; (void)y; (void)w; (void)str; (void)fg; (void)bg; (void)scale;
}
uint16_t lcd_text_width(const char *text, uint8_t scale) { return (uint16_t)(strlen(text) * 6u * scale); }
uint32_t load_counter_read(void) { return 0; }
uint32_t load_counter_elapsed(uint32_t start, uint32_t end) { return end - start; }
void battery_update(void) {}
void battery_update_charging_status(void) {}
uint16_t battery_millivolts(void) { return 4000; }
static uint8_t batt_pct = 80;
static uint8_t batt_charging;
uint8_t battery_percent(void) { return batt_pct; }
uint8_t battery_is_charging(void) { return batt_charging; }
void fw_update_status(fw_update_status_t *status) { memset(status, 0, sizeof(*status)); }

static void setup(void) {
    siggen_shutdown();
    gen_sweep_mode = gen_fm_mode = 0;
    gen_sweep_elapsed_ms = gen_fm_phase = 0;
    gen_deferred_apply = gen_deferred_apply_ms = 0;
    bode_siggen_active = bode_is_sweeping = bode_saved.valid = 0;
    scope_fft_src = 0;
    gen_running = ui.running = 1;
    gen_output_applied = 0;
    ui.mode = UI_MODE_GEN;
    ui.overlay = UI_OVERLAY_NONE;
    ui.gen_param = GEN_PARAM_FREQ;
    ui.gen_wave = SIGGEN_WAVE_SINE;
    ui.gen_freq_hz = 1000;
    ui.gen_duty_percent = 50;
    ui.gen_amp_tenths_v = 33;
    ui.scope_timebase = 7;
    gen_apply();
}

static void assert_zero_output(void) {
    for (unsigned i = 0; i < FPGA_SAMPLE_COUNT; ++i) assert(output_buffer[i] == 0);
}

static void test_mode_switches(void) {
    for (uint8_t modulation = 0; modulation < 3; ++modulation) {
        setup();
        gen_sweep_mode = modulation == 1;
        gen_fm_mode = modulation == 2;
        gen_sweep_ms = 1000;
        siggen_sweep_start_hz = 100;
        siggen_sweep_stop_hz = 10000;
        gen_apply();
        ui_switch_mode(UI_MODE_SCOPE);
        uint32_t span = scope_span;
        assert(gen_running && gen_output_applied && tuning_word);
        ui_tick(20);
        assert(gen_running && tuning_word && scope_span == span);
        ui_switch_mode(UI_MODE_DMM);
        assert(!tuning_word && !gen_running && !gen_output_applied && !gen_deferred_apply);
        assert_zero_output();
        unsigned writes = timing_writes;
        for (unsigned i = 0; i < 10; ++i) ui_tick(20);
        assert(!tuning_word && timing_writes == writes);
        ui_switch_mode(UI_MODE_GEN);
        assert(!ui.running && !gen_running && !tuning_word);
        ui.running = gen_running = 1;
        gen_apply();
        assert(tuning_word && gen_output_applied);
    }
}

static void test_failed_csv(void) {
    setup();
    ui.gen_wave = SIGGEN_WAVE_ARBITRARY;
    arb_file_index = 0;
    file_load_ok = 1;
    arb_load_waveform();
    gen_apply();
    uint16_t count;
    assert(siggen_get_arb_waveform(&count) && count == 3 && output_buffer[FPGA_SAMPLE_COUNT / 3u] > 200);
    unsigned uploads = buffer_writes;
    arb_file_index = 1;
    file_load_ok = 0;
    arb_load_waveform();
    gen_apply();
    assert(!arb_loaded && !arb_sample_count && !siggen_get_arb_waveform(&count) && !count);
    assert(buffer_writes == uploads + 1);
    assert_zero_output();
    ui.gen_amp_tenths_v = 20;
    gen_apply();
    assert_zero_output();
    file_load_ok = 1;
    arb_load_waveform();
    gen_apply();
    assert(arb_loaded && output_buffer[FPGA_SAMPLE_COUNT / 3u] > 100);
    available_files = 0;
    arb_load_waveform();
    gen_apply();
    assert(!siggen_get_arb_waveform(&count) && !count);
    assert_zero_output();
    available_files = 2;
}

static void test_deferred_uploads(void) {
    for (uint8_t fm = 0; fm < 2; ++fm) {
        setup();
        gen_sweep_mode = !fm;
        gen_fm_mode = fm;
        gen_fm_freq_hz = 5;
        gen_sweep_ms = 1000;
        siggen_sweep_start_hz = 100;
        siggen_sweep_stop_hz = 10000;
        gen_apply();
        for (uint8_t param = GEN_PARAM_DUTY; param <= GEN_PARAM_AMP; ++param) {
            ui.gen_wave = SIGGEN_WAVE_SQUARE;
            gen_apply();
            ui.gen_param = param;
            gen_freq_edit_pos = param == GEN_PARAM_DUTY ? 2u : 1u;
            unsigned uploads = buffer_writes;
            uint32_t old_word = tuning_word;
            assert(gen_adjust_current_value(-1, 0) == 2);
            for (unsigned i = 0; i < 4; ++i) ui_tick(20);
            assert(buffer_writes == uploads && gen_deferred_apply && gen_deferred_apply_ms == 20);
            assert(tuning_word != old_word);
            assert(gen_adjust_current_value(-1, 0) == 2);
            for (unsigned i = 0; i < 4; ++i) ui_tick(20);
            assert(buffer_writes == uploads && gen_deferred_apply);
            ui_tick(20);
            assert(buffer_writes == uploads + 1 && !gen_deferred_apply);
        }
    }
    siggen_shutdown();
    unsigned writes = timing_writes;
    siggen_set_frequency(2000);
    assert(!tuning_word && writes == timing_writes);
}

static void test_bode_ownership(void) {
    setup();
    gen_sweep_mode = 1;
    gen_sweep_ms = 1000;
    siggen_sweep_start_hz = 100;
    siggen_sweep_stop_hz = 10000;
    ui.gen_amp_tenths_v = 20;
    gen_schedule_deferred_apply();
    ui.mode = UI_MODE_SCOPE;
    ui.running = 0;
    bode_start_hz = 1000;
    bode_stop_hz = 10000;
    ui_settings.siggen_amp_tenths_v = 33;
    bode_begin_sweep();
    assert(bode_siggen_active);
    uint32_t word = tuning_word;
    uint32_t span = scope_span;
    unsigned uploads = buffer_writes;
    unsigned writes = timing_writes;
    for (unsigned i = 0; i < 10; ++i) ui_tick(20);
    assert(tuning_word == word && scope_span == span);
    assert(buffer_writes == uploads && timing_writes == writes && gen_deferred_apply);
    bode_shutdown(1);
    assert(!bode_siggen_active && gen_running && !gen_deferred_apply);
    ui_tick(20);
    assert(timing_writes > writes);
}

// A sweep must never wait forever: a disabled channel stops it, a silent
// input skips the step after a bounded number of frames.
static void test_bode_never_stalls(void) {
    setup();
    ui.mode = UI_MODE_SCOPE;
    bode_start_hz = 1000;
    bode_stop_hz = 10000;
    bode_steps = 5;
    scope_ch_enabled[0] = scope_ch_enabled[1] = 1;
    bode_begin_sweep();
    scope_fft_src = 4;
    assert(bode_is_sweeping && bode_siggen_active);

    // the remote API refuses to retune the generator meanwhile
    ui_remote_gen_t g;
    ui_remote_gen(&g);
    g.freq_hz = 5000;
    assert(ui_remote_set_gen(&g, UI_REMOTE_GEN_FREQ) == UI_REMOTE_E_BUSY);

    memset(scope_samples, 128, sizeof(scope_samples));   // flat: no signal
    scope_frame_valid = 1;
    unsigned frames = 0;
    while (bode_current_step == 0 && frames < 1000) {
        scope_frame_valid = 1;                                   // a new captured frame
        bode_sweep_service();
        ++frames;
    }
    assert(bode_current_step == 1 && frames <= BODE_DWELL_FRAMES + BODE_RETRY_FRAMES + 1u);
    assert(bode_gain_db[0] == BODE_GAIN_FLOOR_DB);

    scope_ch_enabled[1] = 0;
    for (unsigned i = 0; i < BODE_DWELL_FRAMES + 2u && bode_is_sweeping; ++i) {
        scope_frame_valid = 1;
        bode_sweep_service();
    }
    assert(!bode_is_sweeping && !bode_siggen_active);
    assert(ui_remote_set_gen(&g, UI_REMOTE_GEN_FREQ) == UI_REMOTE_OK);

    // The points measured before the stop are exported (BOD_nn.CSV, BODE?).
    assert(bode_result_count() == 1u);
    uint32_t size;
    assert(ui_remote_bode_begin(&size));
    assert(size == strlen("# OpenScope F2C23T Bode plot " FIRMWARE_VERSION_TEXT ", points 1\r\n"
                          "freq_hz,gain_db,phase_deg\r\n") + 26u);
    char csv[256] = {0};
    assert(ui_remote_bode_read(0, (uint8_t *)csv, (uint16_t)size));
    assert(strstr(csv, "freq_hz,gain_db,phase_deg\r\n    1000,  -60.00,   0.0\r\n"));
    bode_gain_db[0] = -3.014f;
    bode_phase_deg[0] = -45.06f;
    assert(ui_remote_bode_read(0, (uint8_t *)csv, (uint16_t)size));
    assert(strstr(csv, "    1000,   -3.01, -45.1\r\n"));
    bode_gain_db[0] = 12.5f;
    bode_phase_deg[0] = 180.0f;
    assert(ui_remote_bode_read(0, (uint8_t *)csv, (uint16_t)size));
    assert(strstr(csv, "    1000,   12.50, 180.0\r\n"));

    // long SAVE on the Bode plot stores the plot data instead of the waveform
    scope_fft_src = 4;
    stored_files = 0;
    capture_screenshot_now();
    assert(stored_files == 1 && !strcmp(stored_name, "BOD_CSV") && strstr(stored, "points 1"));
    scope_ch_enabled[1] = 1;
    scope_fft_src = 0;
}

// The data logger: CH1 long on the multimeter starts it, leaving the screen
// saves LOG_nn.CSV; it keeps the meter awake while recording.
static void test_data_logger(void) {
    setup();
    ui_switch_mode(UI_MODE_DMM);
    ui_handle_keys(KEY_CH1_LONG);
    assert(dmm_log_active());
    ui_remote_log_t lg;
    ui_remote_log(&lg);
    assert(lg.active && lg.interval_s == 1 && lg.samples == 0);   // the first sample comes with the next tick
    for (unsigned i = 0; i < 150; ++i) ui_tick(20);               // 3 s
    ui_remote_log(&lg);
    assert(lg.samples == 3);   // at 20, 1020 and 2020 ms
    assert(!ui_auto_sleep_due() && ui.sleep_ms == 0);
    stored_files = 0;
    ui_switch_mode(UI_MODE_GEN);
    assert(!dmm_log_active() && stored_files == 1 && !strcmp(stored_name, "LOG_CSV"));
    assert(strstr(stored, "DMM log " FIRMWARE_VERSION_TEXT ", mode ") &&
           strstr(stored, "index,time_s,value,unit\r\n0,0,,\r\n1,1,,\r\n2,2,,\r\n") && !strstr(stored, "\n3,3"));
    assert(ui_remote_log_start(5) == UI_REMOTE_E_STATE);          // multimeter only

    ui_switch_mode(UI_MODE_DMM);
    assert(ui_remote_log_start(0) == UI_REMOTE_E_RANGE);
    assert(ui_remote_log_start(2) == UI_REMOTE_OK);
    ui_tick(20);
    store_ok = 0;
    assert(ui_remote_log_stop() == UI_REMOTE_E_STORAGE && !dmm_log_active());
    store_ok = 1;
    assert(ui_remote_log_stop() == UI_REMOTE_OK);                 // already stopped
}

static void test_arb_upload(void) {
    static const uint8_t first[3] = {0, 128, 255};
    static const uint8_t last[1] = {7};
    ui_remote_arb_t a;
    uint8_t index = 0;

    ui_switch_mode(UI_MODE_GEN);
    assert(ui_remote_arb_data(first, 3) == UI_REMOTE_E_STATE);   // no ARB:LOAD yet
    assert(ui_remote_arb_begin(1) == UI_REMOTE_E_RANGE);
    assert(ui_remote_arb_begin(2049) == UI_REMOTE_E_RANGE);
    assert(ui_remote_arb_begin(4) == UI_REMOTE_OK);
    assert(ui_remote_arb_data(first, 3) == UI_REMOTE_OK);
    ui_remote_arb(&a);
    assert(a.pending == 1);
    assert(ui_remote_arb_end() == UI_REMOTE_E_RANGE);            // one sample short: dropped
    assert(ui_remote_arb_end() == UI_REMOTE_E_STATE);
    assert(ui_remote_arb_begin(4) == UI_REMOTE_OK);
    assert(ui_remote_arb_data(first, 3) == UI_REMOTE_OK);
    assert(ui_remote_arb_data(first, 3) == UI_REMOTE_E_RANGE);  // more than announced
    assert(ui_remote_arb_begin(4) == UI_REMOTE_OK);
    assert(ui_remote_arb_data(first, 3) == UI_REMOTE_OK);
    assert(ui_remote_arb_data(last, 1) == UI_REMOTE_OK);
    assert(ui_remote_arb_end() == UI_REMOTE_OK);
    assert(ui.gen_wave == SIGGEN_WAVE_ARBITRARY && arb_sample_count == 4);
    ui_remote_arb(&a);
    assert(a.count == 4 && a.from_usb && !a.pending);
    {
        uint16_t n;
        const uint8_t *w = siggen_get_arb_waveform(&n);
        assert(n == 4 && w[1] == 128 && w[3] == 7);
    }
    stored_files = 0;
    assert(ui_remote_arb_save(&index) == UI_REMOTE_OK && index == 1);
    assert(stored_files == 1 && !strcmp(stored_name, "ARB_CSV") && !strcmp(stored, "0\n128\n255\n7\n"));
    store_ok = 0;
    assert(ui_remote_arb_save(&index) == UI_REMOTE_E_STORAGE);
    store_ok = 1;
}

static void test_battery_warning(void) {
    setup();
    batt_pct = 9;
    ui.battery_low = 0;
    ui.battery_low_count = 0;
    battery_low_update();
    battery_low_update();
    assert(!ui.battery_low);                       // a dip is not enough
    batt_pct = 40;
    battery_low_update();
    batt_pct = 9;
    battery_low_update();
    battery_low_update();
    assert(!ui.battery_low);                       // the count restarted
    beep_preview_requested = 0;
    battery_low_update();
    assert(ui.battery_low && beep_preview_requested && ui_build_status().battery_low);
    batt_pct = 12;
    battery_low_update();
    assert(ui.battery_low);                        // hysteresis
    batt_charging = 1;
    battery_low_update();
    assert(!ui.battery_low);
    batt_charging = 0;
    batt_pct = 80;
    battery_low_update();
}

// Long F1..F4 must switch the function even with the sweep menu open.
static void test_direct_mode_keys_leave_menus(void) {
    setup();
    ui.mode = UI_MODE_GEN;
    ui.overlay = UI_OVERLAY_NONE;
    ui_handle_keys(KEY_CH1_LONG);
    assert(gen_sweep_menu_active);
    ui_handle_keys(KEY_MOVE_LONG);
    assert(!gen_sweep_menu_active && ui.mode != UI_MODE_GEN);
}

// The per-screen strategy table routes each key to the right handler.
static void test_screen_key_routing(void) {
    setup();
    // generator: F2 selects the frequency, OK switches the output
    ui.gen_param = GEN_PARAM_WAVE;
    ui_handle_keys(KEY_F2);
    assert(ui.gen_param == GEN_PARAM_FREQ);
    uint8_t running = gen_running;
    ui_handle_keys(KEY_OK);
    assert(gen_running == !running && ui.running == gen_running);
    ui_handle_keys(KEY_F4);
    assert(ui.gen_param == GEN_PARAM_AMP);

    // oscilloscope: F1..F4 act on the chip above them, MENU closes a menu
    ui_switch_mode(UI_MODE_SCOPE);
    ui.overlay = UI_OVERLAY_NONE;
    scope_clear_menus();
    ui_handle_keys(KEY_F2);
    assert(ui.scope_cursor_menu && ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_MODE);
    uint8_t cursor = ui.scope_cursor_mode;
    ui_handle_keys(KEY_F2);   // the mode chip is above F2: a second press changes it
    assert(ui.scope_cursor_menu && ui.scope_cursor_mode != cursor);
    ui_handle_keys(KEY_F3);
    assert(ui.scope_cursor_menu_sel == SCOPE_CURSOR_MENU_FIRST && ui.scope_cursor_sel == 0);
    ui_handle_keys(KEY_MENU);
    assert(!scope_any_menu_open() && ui.overlay == UI_OVERLAY_NONE);
    uint8_t glow = ui.scope_afterglow;
    ui_handle_keys(KEY_SAVE);
    assert(ui.scope_afterglow == !glow);

    ui_handle_keys(KEY_F4);   // measurements open on the MEASURE ON/OFF chip above F4
    assert(ui.scope_measure_menu && ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_VISIBLE);
    uint8_t visible = scope_measure_visible;
    ui_handle_keys(KEY_F4);
    assert(ui.scope_measure_menu && scope_measure_visible == !visible);
    uint8_t mask = scope_measure_mask[0];
    ui_handle_keys(KEY_MOVE);   // F1: select CH1, then toggle it
    assert(ui.scope_measure_menu_sel == SCOPE_MEASURE_MENU_CH1 && scope_measure_mask[0] == mask);
    ui_handle_keys(KEY_MOVE);
    assert(scope_measure_mask[0] != mask);
    ui_handle_keys(KEY_MENU);
    assert(!ui.scope_measure_menu);

    ui_handle_keys(KEY_F3);   // trigger: F3 stays on MODE and cycles it
    assert(ui.scope_trigger_menu && ui.scope_param == SCOPE_PARAM_TRIG_TYPE);
    uint8_t trig = ui.scope_trigger_mode;
    ui_handle_keys(KEY_F3);
    assert(ui.scope_trigger_menu && ui.scope_trigger_mode != trig);
    ui_handle_keys(KEY_F4);
    assert(ui.scope_param == SCOPE_PARAM_TRIG_LEVEL);
    ui_handle_keys(KEY_MENU);
    assert(!ui.scope_trigger_menu);

    ui_handle_keys(KEY_CH1);   // channel menu opens on V/DIV, up/down scale at once
    assert(ui.scope_channel_menu && ui.scope_param == SCOPE_PARAM_GAIN);
    uint8_t vdiv = scope_vdiv_ch[0];
    ui_handle_keys(KEY_UP);
    assert(scope_vdiv_ch[0] != vdiv);
    ui_handle_keys(KEY_F2);    // select PROBE: up/down now toggle the probe, not the scale
    vdiv = scope_vdiv_ch[0];
    uint8_t probe = scope_probe_x10[0];
    ui_handle_keys(KEY_UP);
    assert(scope_probe_x10[0] != probe && scope_vdiv_ch[0] == vdiv);
    ui_handle_keys(KEY_CH1);
    assert(!ui.scope_channel_menu);

    vdiv = scope_vdiv_ch[0];   // no menu: up/down scale the active channel
    ui.active_ch = 1;
    ui_handle_keys(KEY_DOWN);
    assert(scope_vdiv_ch[0] != vdiv && !scope_any_menu_open());
    ui_handle_keys(KEY_MENU);  // with no scope menu open MENU opens the mode menu
    assert(ui.overlay == UI_OVERLAY_MODE_MENU);
    ui.overlay = UI_OVERLAY_NONE;

    // multimeter: F1 walks DC V -> AC V -> ohms, CH2 restarts statistics
    ui_switch_mode(UI_MODE_DMM);
    ui.overlay = UI_OVERLAY_NONE;
    ui.dmm_mode = DMM_MODE_DCV;
    ui_handle_keys(KEY_MOVE);
    assert(ui.dmm_mode == DMM_MODE_ACV);
    ui_handle_keys(KEY_MOVE);
    assert(ui.dmm_mode == DMM_MODE_RES);
    ui_handle_keys(KEY_F4);
    assert(ui.dmm_mode == DMM_MODE_AC_HI_CURR);
    ui_handle_keys(KEY_AUTO);
    assert(ui.dmm_mode == DMM_MODE_AUTO && ui.auto_range);
    ui_switch_mode(UI_MODE_GEN);
}

static void test_waveform_bounds(void) {
    static const uint8_t duties[] = {1, 10, 49, 50, 99, 100};
    uint8_t arb[] = {0, 255, 0, 64};
    siggen_set_arb_waveform(arb, sizeof(arb));
    for (uint8_t wave = 0; wave < SIGGEN_WAVE_COUNT; ++wave) {
        for (uint8_t amp = 1; amp <= 33; ++amp) {
            for (unsigned d = 0; d < sizeof(duties); ++d) {
                siggen_configure(1, wave, 1000, duties[d], amp);
                for (unsigned i = 0; i < FPGA_SAMPLE_COUNT; ++i) {
                    assert(output_buffer[i] <= (uint32_t)amp * 100u * 255u / 3300u);
                }
            }
        }
    }
    siggen_shutdown();
    assert_zero_output();
    siggen_set_arb_waveform(0, 0);
}

static void test_settings_export(void) {
    ui.overlay = UI_OVERLAY_SETTINGS;
    ui.settings_row = SETTINGS_BOOT_EXPORT_ROW;
    ui.boot_export_state = BOOT_EXPORT_UI_NONE;
    assert(SETTINGS_BOOT_EXPORT_ROW == SETTINGS_ROW_COUNT - 2u);
    ui_handle_menu_keys(KEY_AUTO);
    assert(ui.boot_export_state == BOOT_EXPORT_UI_NONE && !boot_exports);
    ui_handle_menu_keys(KEY_OK);
    assert(ui.boot_export_state == BOOT_EXPORT_UI_CONFIRM && !boot_exports);
    ui_handle_menu_keys(KEY_OK | KEY_REPEAT);
    assert(ui.boot_export_state == BOOT_EXPORT_UI_CONFIRM && !boot_exports);
    ui_handle_menu_keys(KEY_MENU);
    assert(ui.boot_export_state == BOOT_EXPORT_UI_NONE && ui.overlay == UI_OVERLAY_SETTINGS);
    ui_handle_menu_keys(KEY_OK);
    ui_handle_menu_keys(KEY_OK);
    assert(boot_exports == 1 && ui.boot_export_state == BOOT_EXPORT_UI_RESULT);
    assert(ui.boot_export_result == BOOT_EXPORT_OK && ui.boot_export_percent == 100);
    ui_handle_menu_keys(KEY_UP);   // physically lower arrow: next row
    assert(ui.settings_row == 0 && ui.boot_export_state == BOOT_EXPORT_UI_NONE);
    for (uint8_t i = 0; i < SETTINGS_SELECTABLE_COUNT; ++i) {
        ui_handle_menu_keys(KEY_UP);
        assert(ui.settings_row < SETTINGS_ROW_COUNT - 1u);
    }
    // left/right on the export row never starts an export
    ui.settings_row = SETTINGS_BOOT_EXPORT_ROW;
    ui_handle_menu_keys(KEY_RIGHT);
    ui_handle_menu_keys(KEY_LEFT);
    assert(boot_exports == 1 && ui.boot_export_state == BOOT_EXPORT_UI_NONE);
}

static void test_persistence(void) {
    setup();
    // the multimeter returns to the last chosen function...
    ui_settings.dmm_mode = DMM_MODE_RES;
    ui_switch_mode(UI_MODE_DMM);
    assert(ui.dmm_mode == DMM_MODE_RES && !ui.auto_range);
    // ...but never to a current range
    ui_settings.dmm_mode = DMM_MODE_DC_HI_CURR;
    ui_switch_mode(UI_MODE_GEN);
    ui_switch_mode(UI_MODE_DMM);
    assert(ui.dmm_mode == DMM_MODE_AUTO);

    // generator frequency survives leaving the generator and a power cycle
    ui_switch_mode(UI_MODE_GEN);
    ui.gen_freq_hz = 12345;
    ui_switch_mode(UI_MODE_DMM);
    ui_switch_mode(UI_MODE_GEN);
    assert(ui.gen_freq_hz == 12345);
    ui_note_runtime_settings();
    assert(ui_settings.siggen_freq_hz == 12345);
    ui.gen_freq_hz = GEN_DEFAULT_FREQ_HZ;
    ui_apply_saved_runtime_settings();
    assert(ui.gen_freq_hz == 12345);
}

// Sweep / Bode frequency fields: four digits plus a unit (Hz, kHz, MHz).
static void test_frequency_fields(void) {
    assert(freq_unit_fit(1) == 0 && freq_unit_fit(9999) == 0);
    assert(freq_unit_fit(10000) == 1 && freq_unit_fit(100000) == 1);
    assert(freq_unit_fit(9999000) == 1 && freq_unit_fit(GEN_MAX_FREQ_HZ) >= 1);

    // 100 kHz loaded from settings must show as 100 kHz, not clamp to 9999 Hz
    uint32_t hz = 100000;
    uint8_t unit = freq_unit_fit(hz);
    assert(freq_clamp_display(hz, unit) == 100);
    freq_field_edit(&hz, &unit, 3, 1);                 // ones digit +1 -> 101 kHz
    assert(hz == 101000);
    freq_field_edit(&hz, &unit, 4, -1);                // Hz would need 101000 > 9999: unit stays kHz
    assert(unit == 1 && hz == 101000);
    freq_field_edit(&hz, &unit, 0, -1);                // thousands 0 -> 9 wraps: 9101 kHz, clamped to max
    assert(hz <= GEN_MAX_FREQ_HZ);

    hz = 5;
    unit = 0;
    freq_field_edit(&hz, &unit, 3, -1);                // 5 -> 4
    assert(hz == 4);
    hz = 1;
    freq_field_edit(&hz, &unit, 3, -1);                // 1 -> 0 is not a frequency: 1 Hz
    assert(hz == 1);

    assert(digit_edit(1234, 0, 1) == 2234 && digit_edit(1234, 3, -1) == 1233);
    assert(digit_edit(9999, 2, 1) == 9909);            // digits wrap independently
    assert(digit_index_step(4, 4, 1) == 0 && digit_index_step(0, 3, -1) == 3);

    // a linear sweep from a stored 0 Hz start still drives at least 1 Hz
    gen_sweep_mode = 1;
    gen_sweep_ms = 1000;
    gen_sweep_elapsed_ms = 0;
    siggen_sweep_start_hz = 0;
    siggen_sweep_stop_hz = 1000;
    assert(gen_get_current_sweep_freq() >= 1);
    gen_sweep_mode = 0;
}

int main(void) {
    test_mode_switches();
    test_failed_csv();
    test_deferred_uploads();
    test_bode_ownership();
    test_bode_never_stalls();
    test_data_logger();
    test_arb_upload();
    test_battery_warning();
    test_direct_mode_keys_leave_menus();
    test_screen_key_routing();
    test_waveform_bounds();
    test_settings_export();
    test_persistence();
    test_frequency_fields();
    printf("generator: mode transitions, CSV failures, deferred uploads, Bode ownership and waveforms passed (HW4=%d)\n", HW_TARGET_HW40);
    return 0;
}
