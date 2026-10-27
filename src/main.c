#include "board.h"
#include "app_config.h"
#include "dmm.h"
#include "display.h"
#include "fw_update.h"
#include "meter.h"
#include "remote.h"
#include "settings.h"
#include "siggen.h"
#include "ui.h"
#include "usb_msc.h"

#include <stdint.h>

static uint16_t diode_beep_hold_ms;
static uint16_t live_beep_hold_ms;
static uint16_t live_beep_phase_ms;
static uint16_t ui_beep_ms;
static uint8_t diode_beep_ready;
static uint8_t diode_beep_was_enabled;
static uint8_t diode_class_last;
static uint8_t diode_class_announced;
static uint16_t diode_class_stable_ms;
static uint16_t diode_chirp_ms;

enum {
    DIODE_BEEP_HOLD_MS = 30,
    KEY_BEEP_MS = 28,
    SETTINGS_BEEP_PREVIEW_MS = 90,
    LIVE_BEEP_HOLD_MS = 450,
    LIVE_BEEP_PERIOD_MS = 180,
    LIVE_BEEP_ON_MS = 45,
    LIVE_BEEP_VOLUME_PERCENT = 70,
    STARTUP_BEEP_MS = 55,
    SHUTDOWN_BEEP_MS = 70,
    STARTUP_INPUT_SETTLE_MS = 200,
    DIODE_CLASS_STABLE_MS = 160,
    DIODE_CHIRP_MS = 110,
    DEFAULT_TONE_HZ = 1000,
};

static void shutdown_now(uint8_t beep) {
    board_dmm_beep_irq_arm(0);
    ui_note_runtime_settings();
    siggen_shutdown();
    if (beep) {
        board_buzzer_set(1);
        delay_ms(SHUTDOWN_BEEP_MS);
    }
    board_buzzer_set(0);
    settings_flush();
    board_power_off();
}

static void dmm_beep_service(uint8_t elapsed_ms) {
    uint8_t dmm_beep_seen;
    uint8_t buzzer_on = 0;
    uint8_t force_full = 0;
    uint8_t fixed_volume = 0;
    uint8_t diode_mode = ui_diode_beep_enabled();
    uint8_t live_mode = ui_live_beep_enabled();

    if (diode_mode && !diode_beep_was_enabled) {
        diode_beep_ready = 0;
        diode_beep_hold_ms = 0;
        board_dmm_beep_irq_arm(0);
        (void)board_dmm_beep_edge_seen();
    } else if (!diode_mode) {
        if (diode_chirp_ms || diode_class_last) {
            diode_chirp_ms = 0;
            diode_class_last = METER_DIODE_NONE;
            board_buzzer_set_tone(DEFAULT_TONE_HZ);
        }
        diode_beep_ready = 0;
    }
    diode_beep_was_enabled = diode_mode;

    if (ui_beep_ms && !diode_mode && !live_mode) {
        board_dmm_beep_irq_arm(0);
        if (elapsed_ms >= ui_beep_ms) {
            ui_beep_ms = 0;
            board_buzzer_set(0);
        } else {
            ui_beep_ms = (uint16_t)(ui_beep_ms - elapsed_ms);
            board_buzzer_set(1);
        }
        return;
    }

    if (diode_mode) {
        board_dmm_beep_irq_force_full(1);
        if (!diode_beep_ready && dmm_reading_is_real()) {
            diode_beep_ready = 1;
            (void)board_dmm_beep_edge_seen();
        }
        if (diode_beep_ready) {
#if HW_TARGET_HW40
            board_dmm_beep_irq_arm(0);
            dmm_beep_seen = dmm_diode_continuity_active();
#else
            board_dmm_beep_irq_arm(1);
            dmm_beep_seen = (uint8_t)(board_dmm_beep_active() || board_dmm_beep_edge_seen());
#endif
        } else {
            board_dmm_beep_irq_arm(0);
            (void)board_dmm_beep_edge_seen();
            dmm_beep_seen = 0;
        }
        if (dmm_beep_seen) {
            diode_beep_hold_ms = DIODE_BEEP_HOLD_MS;
        } else if (diode_beep_hold_ms > elapsed_ms) {
            diode_beep_hold_ms = (uint16_t)(diode_beep_hold_ms - elapsed_ms);
        } else {
            diode_beep_hold_ms = 0;
        }
        live_beep_hold_ms = 0;
        live_beep_phase_ms = 0;
        buzzer_on = diode_beep_hold_ms ? 1u : 0u;
        force_full = 1;

        // Pitched chirp once per newly connected diode: Schottky high, silicon
        // middle, LED low. Continuity keeps the normal tone.
        {
            uint8_t cls = (dmm_value_is_numeric() && dmm_reading_is_real())
                              ? meter_diode_class_hyst(diode_class_last, dmm_value_fixed_units(), dmm_unit_text())
                              : METER_DIODE_NONE;
            uint16_t tone = meter_diode_tone_hz(cls);
            if (cls != diode_class_last) {
                diode_class_last = cls;
                diode_class_stable_ms = 0;
                diode_class_announced = 0;
            } else if (diode_class_stable_ms < DIODE_CLASS_STABLE_MS) {
                diode_class_stable_ms = (uint16_t)(diode_class_stable_ms + elapsed_ms);
            }
            if (tone && !diode_class_announced && !diode_beep_hold_ms &&
                diode_class_stable_ms >= DIODE_CLASS_STABLE_MS) {
                diode_class_announced = 1;
                diode_chirp_ms = DIODE_CHIRP_MS;
                board_buzzer_set_tone(tone);
            }
            if (diode_chirp_ms) {
                buzzer_on = 1;
                if (diode_chirp_ms > elapsed_ms) {
                    diode_chirp_ms = (uint16_t)(diode_chirp_ms - elapsed_ms);
                } else {
                    diode_chirp_ms = 0;
                    board_buzzer_set_tone(DEFAULT_TONE_HZ);
                }
            }
        }
    } else if (live_mode) {
        board_dmm_beep_irq_force_full(0);
        board_dmm_beep_irq_arm(0);
        (void)board_dmm_beep_edge_seen();
        dmm_beep_seen = dmm_live_wire_active();
        if (dmm_beep_seen) {
            if (!live_beep_hold_ms) {
                live_beep_phase_ms = 0;
            }
            live_beep_hold_ms = LIVE_BEEP_HOLD_MS;
        } else if (live_beep_hold_ms > elapsed_ms) {
            live_beep_hold_ms = (uint16_t)(live_beep_hold_ms - elapsed_ms);
        } else {
            live_beep_hold_ms = 0;
        }

        if (live_beep_hold_ms) {
            live_beep_phase_ms = (uint16_t)(live_beep_phase_ms + elapsed_ms);
            if (live_beep_phase_ms >= LIVE_BEEP_PERIOD_MS) {
                live_beep_phase_ms = (uint16_t)(live_beep_phase_ms % LIVE_BEEP_PERIOD_MS);
            }
        } else {
            live_beep_phase_ms = 0;
        }
        diode_beep_hold_ms = 0;
        buzzer_on = (live_beep_hold_ms && live_beep_phase_ms < LIVE_BEEP_ON_MS) ? 1u : 0u;
        fixed_volume = LIVE_BEEP_VOLUME_PERCENT;
    } else {
        board_dmm_beep_irq_arm(0);
        diode_beep_hold_ms = 0;
        live_beep_hold_ms = 0;
        live_beep_phase_ms = 0;
        (void)board_dmm_beep_edge_seen();
    }

    ui_set_live_wire_detected((uint8_t)(live_mode && live_beep_hold_ms));

    if (ui_beep_ms && !buzzer_on) {
        if (elapsed_ms >= ui_beep_ms) {
            ui_beep_ms = 0;
            board_buzzer_set(0);
        } else {
            ui_beep_ms = (uint16_t)(ui_beep_ms - elapsed_ms);
            board_buzzer_set(1);
        }
    } else if (force_full) {
        if (buzzer_on) {
            ui_beep_ms = 0;
        }
        board_buzzer_set_full(buzzer_on);
    } else if (fixed_volume) {
        if (buzzer_on) {
            ui_beep_ms = 0;
        }
        board_buzzer_set_percent(buzzer_on, fixed_volume);
    } else if (ui_beep_ms) {
        if (elapsed_ms >= ui_beep_ms) {
            ui_beep_ms = 0;
            board_buzzer_set(0);
        } else {
            ui_beep_ms = (uint16_t)(ui_beep_ms - elapsed_ms);
            board_buzzer_set(1);
        }
    } else {
        board_buzzer_set(buzzer_on);
    }
}

int main(void) {
    uint16_t input_settle_ms = STARTUP_INPUT_SETTLE_MS;

    board_init();
    battery_init();
    input_init();
    dmm_init();
    board_buzzer_init();

    lcd_init();
    usb_msc_init();
    ui_init();
    lcd_display_on();
    delay_ms(50);
    board_backlight_set(1);
    load_counter_init();
    ui_beep_ms = STARTUP_BEEP_MS;

    while (1) {
        uint32_t active_start = load_counter_read();
        if (dmm_poll()) {
            dmm_beep_service(0);
            ui_dmm_measurement_updated();
        }
        uint32_t events = input_pressed_events();
        if (events && !input_settle_ms) {
            if (events & KEY_POWER) {
                shutdown_now(1);
            }
            ui_handle_keys(events);
            if (events & KEY_REPEAT) {
                ui_beep_ms = 0;
            } else if (ui_consume_beep_preview()) {
                ui_beep_ms = SETTINGS_BEEP_PREVIEW_MS;
            } else {
                ui_beep_ms = KEY_BEEP_MS;
            }
            dmm_beep_service(0);
        } else {
            ui_tick(20);
        }
        if (ui_auto_sleep_due()) {
            shutdown_now(0);
        }
        fw_update_service();
        remote_poll();
        uint32_t active_ticks = load_counter_elapsed(active_start, load_counter_read());

        uint32_t idle_start = load_counter_read();
        for (uint8_t i = 0; i < 20u; ++i) {
            usb_msc_poll();
            delay_ms(1);
            dmm_beep_service(1);
        }
        dmm_tick(20);
        if (input_settle_ms > 20u) {
            input_settle_ms = (uint16_t)(input_settle_ms - 20u);
        } else {
            input_settle_ms = 0;
        }
        uint32_t idle_ticks = load_counter_elapsed(idle_start, load_counter_read());
        ui_set_load_sample(active_ticks, idle_ticks);
    }
}
