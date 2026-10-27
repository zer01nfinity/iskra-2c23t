// Multimeter screen: readings, HOLD / REL / range lock, statistics, view model.
#include "ui_internal.h"

static uint8_t dmm_has_real_numeric_reading(void);
meter_stats_t dmm_stats;
static uint8_t dmm_stats_zero_count;
static uint8_t dmm_stats_zero_idle;
meter_range_t dmm_range;
static char dmm_range_value[12];
uint8_t dmm_hold_active;
uint8_t dmm_rel_active;
uint8_t dmm_live_wire_alert;
static int32_t dmm_rel_ref_fixed;
static dmm_cont_catch_t dmm_catch;
static char dmm_hold_value[10];
static char dmm_hold_unit[6];
static char dmm_rel_unit[6];
static char dmm_rel_value[12];
static char dmm_rel_ref_value[10];

static const char *const dmm_values[] = {
    "12.346", "12.346", "0.218", "1.204", "0.624", "0.047",
    "LIVE", "0.000", "23.8", "0.000", "0.000", "0.000", "0.000",
};
static const char *const dmm_units[] = {
    "V", "V", "V", "KOHM", "V", "UF", "", "OHM", "DEG", "A", "A", "MA", "MA",
};

uint8_t dmm_group_first(uint8_t mode) {
    if (mode >= DMM_MODE_AC_HI_CURR) {
        return DMM_MODE_AC_HI_CURR;
    }
    if (mode == DMM_MODE_DIODE || mode == DMM_MODE_CAP) {
        return DMM_MODE_DIODE;
    }
    if (mode >= DMM_MODE_LIVE) {
        return DMM_MODE_LIVE;
    }
    return DMM_MODE_DCV;
}

uint8_t dmm_group_count(uint8_t first) {
    if (first == DMM_MODE_AC_HI_CURR) {
        return 4;
    }
    if (first == DMM_MODE_LIVE) {
        return 2;
    }
    if (first == DMM_MODE_DIODE) {
        return 2;
    }
    return 3;
}

static uint8_t dmm_mode_uses_real_reading(void) {
    return ui.dmm_mode < DMM_MODE_COUNT;
}

uint8_t dmm_sanitize_mode(uint8_t mode) {
    if (mode == DMM_MODE_CONT) {
        return DMM_MODE_DIODE;
    }
    return mode < DMM_MODE_COUNT ? mode : DMM_MODE_AUTO;
}

static void format_signed_fixed(int32_t value, char out[12]) {
    uint8_t pos = 0;
    uint32_t abs_value;
    uint32_t whole;
    uint16_t frac;

    if (value < 0) {
        out[pos++] = '-';
        abs_value = (uint32_t)(-value);
    } else {
        abs_value = (uint32_t)value;
    }

    whole = abs_value / DMM_VALUE_SCALE;
    frac = (uint16_t)(abs_value % DMM_VALUE_SCALE);
    if (whole > 9999u) {
        text_copy(out, value < 0 ? "-OVER" : "OVER", 10);
        return;
    }

    if (whole >= 1000u) {
        out[pos++] = (char)('0' + whole / 1000u);
    }
    if (whole >= 100u) {
        out[pos++] = (char)('0' + (whole / 100u) % 10u);
    }
    if (whole >= 10u) {
        out[pos++] = (char)('0' + (whole / 10u) % 10u);
    }
    out[pos++] = (char)('0' + whole % 10u);
    out[pos++] = '.';
    out[pos++] = (char)('0' + frac / 1000u);
    out[pos++] = (char)('0' + (frac / 100u) % 10u);
    out[pos++] = (char)('0' + (frac / 10u) % 10u);
    out[pos++] = (char)('0' + frac % 10u);
    out[pos] = 0;
}

void dmm_stats_reset(void) {
    meter_stats_reset(&dmm_stats);
    dmm_stats_zero_count = 0;
    dmm_stats_zero_idle = 0;
}

void dmm_range_unlock(void) {
    dmm_range.active = 0;
}

// Statistics follow the live reading in every unit prefix the chip autoranges
// through; a stretch of near-zero readings (probes lifted) starts a new session.
void dmm_stats_update(void) {
    int32_t sample;
    uint8_t near_zero;

    if (ui.mode != UI_MODE_DMM || dmm_hold_active) {
        return;
    }
    if (!dmm_has_reading() || !dmm_value_is_numeric() || !dmm_reading_is_real()) {
        return;
    }
    sample = dmm_value_fixed_units();
    near_zero = (uint8_t)(sample <= 50 && sample >= -50);

    if (near_zero) {
        if (dmm_stats_zero_count < DMM_STATS_ZERO_RESET_SAMPLES) {
            ++dmm_stats_zero_count;
        }
        if (dmm_stats_zero_count >= DMM_STATS_ZERO_RESET_SAMPLES) {
            meter_stats_reset(&dmm_stats);
            dmm_stats_zero_idle = 1;
            return;
        }
    } else {
        dmm_stats_zero_count = 0;
        if (dmm_stats_zero_idle) {
            meter_stats_reset(&dmm_stats);
            dmm_stats_zero_idle = 0;
        }
    }
    meter_stats_add(&dmm_stats, sample, dmm_unit_text(), meter_text_decimals(dmm_value_text_honest()));
}

static uint8_t dmm_live_open_display(void) {
    return dmm_has_reading() && text_equal(dmm_value_text(), "OPEN");
}

static uint8_t dmm_live_wire_detected(void) {
    return ui.dmm_mode == DMM_MODE_LIVE && dmm_live_wire_alert;
}

static const char *dmm_live_display_value(void) {
    if (dmm_live_open_display()) {
        return "OPEN";
    }
    if (!dmm_has_reading()) {
        return "";
    }
    if (ui.dmm_mode == DMM_MODE_LIVE) {
        return "LIVE";
    }
    if (dmm_range.active && dmm_value_is_numeric() &&
        meter_range_render(&dmm_range, dmm_value_fixed_units(), dmm_unit_text(), dmm_range_value)) {
        return dmm_range_value;
    }
    return dmm_mode_uses_real_reading() ? dmm_value_text_honest() : dmm_values[ui.dmm_mode];
}

static const char *dmm_live_display_unit(void) {
    if (ui.dmm_mode == DMM_MODE_AUTO) {
        return dmm_has_reading() && !text_equal(dmm_value_text(), "AUTO") ? dmm_unit_text() : "";
    }
    if (dmm_live_open_display()) {
        return "";
    }
    if (!dmm_has_reading()) {
        return "";
    }
    if (ui.dmm_mode == DMM_MODE_LIVE) {
        return "";
    }
    if (dmm_range.active && dmm_value_is_numeric()) {
        return meter_unit_name(dmm_range.unit);
    }
    return dmm_mode_uses_real_reading() ? dmm_unit_text() : dmm_units[ui.dmm_mode];
}

static const char *dmm_rel_display_value(void) {
    const char *unit = dmm_live_display_unit();

    if (!dmm_has_reading() || !dmm_value_is_numeric()) {
        return "-----";
    }
    if (!text_equal(unit, dmm_rel_unit)) {
        return "RANGE";
    }

    format_signed_fixed((int32_t)(dmm_value_fixed_units() - dmm_rel_ref_fixed), dmm_rel_value);
    return dmm_rel_value;
}

__attribute__((noinline)) const char *dmm_display_value(void) {
    if (dmm_hold_active) {
        return dmm_hold_value;
    }
    return dmm_rel_active ? dmm_rel_display_value() : dmm_live_display_value();
}

__attribute__((noinline)) const char *dmm_display_unit(void) {
    if (dmm_hold_active) {
        return dmm_hold_unit;
    }
    return dmm_rel_active ? dmm_rel_unit : dmm_live_display_unit();
}

static uint8_t dmm_current_mode(void) {
    return ui.dmm_mode == DMM_MODE_AC_HI_CURR ||
           ui.dmm_mode == DMM_MODE_DC_HI_CURR ||
           ui.dmm_mode == DMM_MODE_AC_LO_CURR ||
           ui.dmm_mode == DMM_MODE_DC_LO_CURR;
}

static uint8_t dmm_high_current_mode(void) {
    return ui.dmm_mode == DMM_MODE_AC_HI_CURR || ui.dmm_mode == DMM_MODE_DC_HI_CURR;
}

__attribute__((noinline)) uint8_t dmm_voltage_warning_level(void) {
    uint32_t mv;
    uint32_t danger_mv;

    if (!dmm_has_reading() || !dmm_value_is_numeric() || !text_equal(dmm_unit_text(), "V")) {
        return 0;
    }
    if (ui.dmm_mode != DMM_MODE_AUTO && ui.dmm_mode != DMM_MODE_DCV && ui.dmm_mode != DMM_MODE_ACV) {
        return 0;
    }

    mv = dmm_value_milli_units() < 0 ? (uint32_t)(-dmm_value_milli_units()) : (uint32_t)dmm_value_milli_units();
    danger_mv = ui.dmm_mode == DMM_MODE_DCV ? 60000u : 30000u;
    if (mv >= danger_mv) {
        return 2;
    }
    if (mv >= 30000u) {
        return 1;
    }
    return 0;
}

static uint8_t dmm_alert_kind(void) {
    uint8_t warning = dmm_voltage_warning_level();
    if (dmm_live_wire_detected()) {
        return SCR_ALERT_LIVE_WIRE;
    }
    if (warning >= 2u) {
        return SCR_ALERT_DANGER_V;
    }
    if (warning) {
        return SCR_ALERT_HIGH_V;
    }
    if (dmm_current_mode()) {
        return dmm_high_current_mode() ? SCR_ALERT_USE_HI_JACK : SCR_ALERT_USE_LO_JACK;
    }
    return SCR_ALERT_NONE;
}

static uint8_t dmm_range_lockable(void) {
    return (uint8_t)(ui.dmm_mode != DMM_MODE_AUTO && ui.dmm_mode != DMM_MODE_LIVE &&
                     ui.dmm_mode != DMM_MODE_DIODE && !dmm_hold_active && !dmm_rel_active &&
                     dmm_has_real_numeric_reading());
}

void dmm_toggle_range_lock(void) {
    if (dmm_range.active) {
        dmm_range_unlock();
        return;
    }
    if (!dmm_range_lockable()) {
        return;
    }
    (void)meter_range_lock(&dmm_range, dmm_value_text_honest(), dmm_unit_text());
}

static char dmm_stat_text[3][12];
static char dmm_db_text[2][12];

static const char *dmm_value_for_view(void) {
    const char *v = dmm_display_value();
    if (text_equal(v, "OPEN")) {
        return tr(STR_OPEN);
    }
    if (text_equal(v, "LIVE")) {
        return tr(STR_LIVE);
    }
    return v;
}

void dmm_build_view(scr_dmm_view_t *v) {
    v->status = ui_build_status();
    v->chrome = ui.chrome_visible;
    v->show_softkeys = 1;
    v->mode = ui.dmm_mode < DMM_MODE_COUNT ? ui.dmm_mode : 0u;
    v->value = dmm_value_for_view();
    v->unit = dmm_display_unit();
    v->hold = dmm_hold_active;
    v->rel = dmm_rel_active;
    v->rel_ref = 0;
    if (dmm_rel_active) {
        v->rel_ref = dmm_rel_ref_value;   // the screen adds the unit (v->unit is the REL unit)
    }
    v->auto_range = 1;   // the meter chip always autoranges; CH1 provides a real range lock
    v->alert = dmm_alert_kind();
    v->stats_valid = (uint8_t)(dmm_stats.valid && dmm_stats.count > 1u);
    if (v->stats_valid) {
        meter_stats_format(&dmm_stats, 0, dmm_stat_text[0]);
        meter_stats_format(&dmm_stats, 1, dmm_stat_text[1]);
        meter_stats_format(&dmm_stats, 2, dmm_stat_text[2]);
    }
    v->stat_min = dmm_stat_text[0];
    v->stat_avg = dmm_stat_text[1];
    v->stat_max = dmm_stat_text[2];
    v->stat_count = dmm_stats.valid ? dmm_stats.count : 0u;
    v->stat_unit = dmm_stats.valid ? meter_unit_name(dmm_stats.unit) : "";
    v->range_locked = dmm_range.active;
    v->range_lockable = dmm_range_lockable();
    v->continuity = (uint8_t)(ui.dmm_mode == DMM_MODE_DIODE && dmm_diode_continuity_active());
    v->diode_class = METER_DIODE_NONE;
    if (ui.dmm_mode == DMM_MODE_DIODE && dmm_value_is_numeric() && dmm_reading_is_real() && !dmm_hold_active) {
        v->diode_class = meter_diode_class(dmm_value_fixed_units(), dmm_unit_text());
    }
    v->db_valid = 0;
    if (ui.dmm_mode == DMM_MODE_ACV && !dmm_hold_active && !dmm_rel_active &&
        dmm_value_is_numeric() && dmm_reading_is_real()) {
        int32_t dbv;
        int32_t dbu;
        if (meter_db(dmm_value_fixed_units(), dmm_unit_text(), 1000000u, &dbv) &&
            meter_db(dmm_value_fixed_units(), dmm_unit_text(), 774597u, &dbu)) {
            meter_format_db(dbv, dmm_db_text[0]);
            meter_format_db(dbu, dmm_db_text[1]);
            v->db_valid = 1;
        }
    }
    v->dbv = dmm_db_text[0];
    v->dbu = dmm_db_text[1];
    dmm_tools_build_view(v);
}

void dmm_pause_for_menu_overlay(void) {
    if (ui.mode != UI_MODE_DMM) {
        return;
    }

    dmm_live_wire_alert = 0;
    dmm_pause();
}

void dmm_apply_selected_mode(void) {
    dmm_cont_catch_reset(&dmm_catch);
    dmm_hold_active = 0;
    dmm_rel_active = 0;
    dmm_range_unlock();
    dmm_stats_reset();
    ui_settings.dmm_mode = ui.dmm_mode;
    settings_note(&ui_settings);
    if (dmm_mode_uses_real_reading()) {
        dmm_set_mode(ui.dmm_mode);
    }
}

static uint8_t dmm_hold_supported(void) {
    return ui.dmm_mode != DMM_MODE_DIODE &&
           ui.dmm_mode != DMM_MODE_LIVE &&
           ui.dmm_mode != DMM_MODE_CONT;
}

static uint8_t dmm_relative_supported(void) {
    return ui.dmm_mode != DMM_MODE_AUTO &&
           ui.dmm_mode != DMM_MODE_DIODE &&
           ui.dmm_mode != DMM_MODE_LIVE &&
           ui.dmm_mode != DMM_MODE_CONT;
}

static uint8_t dmm_has_real_numeric_reading(void) {
    return dmm_reading_is_real() && dmm_has_reading() && dmm_value_is_numeric();
}

void dmm_toggle_hold(void) {
    if (dmm_hold_active) {
        dmm_hold_active = 0;
        dmm_stats_reset();
        return;
    }
    if (!dmm_hold_supported() || !dmm_has_real_numeric_reading()) {
        return;
    }

    text_copy(dmm_hold_value, dmm_live_display_value(), sizeof(dmm_hold_value));
    text_copy(dmm_hold_unit, dmm_live_display_unit(), sizeof(dmm_hold_unit));
    dmm_hold_active = 1;
    dmm_stats_reset();
}

void dmm_toggle_relative(void) {
    if (dmm_rel_active) {
        dmm_rel_active = 0;
        dmm_stats_reset();
        return;
    }
    if (!dmm_relative_supported() || !dmm_has_real_numeric_reading()) {
        return;
    }

    dmm_hold_active = 0;
    dmm_range_unlock();   // REL compares chip units; a locked range shows others
    dmm_rel_ref_fixed = dmm_value_fixed_units();
    text_copy(dmm_rel_ref_value, dmm_live_display_value(), sizeof(dmm_rel_ref_value));
    text_copy(dmm_rel_unit, dmm_live_display_unit(), sizeof(dmm_rel_unit));
    format_signed_fixed(0, dmm_rel_value);
    dmm_rel_active = 1;
    dmm_stats_reset();
}

static void dmm_step_diode_group(int8_t dir) {
    static const uint8_t modes[] = {DMM_MODE_DIODE, DMM_MODE_CAP};
    uint8_t idx = 0;
    uint8_t found = 0;

    for (uint8_t i = 0; i < (uint8_t)sizeof(modes); ++i) {
        if (ui.dmm_mode == modes[i]) {
            idx = i;
            found = 1;
            break;
        }
    }

    if (!found) {
        idx = 0;
    } else if (dir > 0) {
        idx = (uint8_t)((idx + 1u) % (uint8_t)sizeof(modes));
    } else {
        idx = idx == 0 ? (uint8_t)(sizeof(modes) - 1u) : (uint8_t)(idx - 1u);
    }

    ui.dmm_mode = modes[idx];
    ui.auto_range = 0;
    dmm_apply_selected_mode();
}

static void dmm_step_live_group(int8_t dir) {
    static const uint8_t modes[] = {DMM_MODE_LIVE, DMM_MODE_TEMP};
    uint8_t idx = ui.dmm_mode == DMM_MODE_TEMP ? 1u : 0u;
    uint8_t found = ui.dmm_mode == DMM_MODE_LIVE || ui.dmm_mode == DMM_MODE_TEMP;

    if (!found) {
        idx = 0;
    } else if (dir > 0) {
        idx = (uint8_t)((idx + 1u) % (uint8_t)sizeof(modes));
    } else {
        idx = idx == 0 ? (uint8_t)(sizeof(modes) - 1u) : (uint8_t)(idx - 1u);
    }

    ui.dmm_mode = modes[idx];
    ui.auto_range = 0;
    dmm_apply_selected_mode();
}

static void dmm_step_current_group(int8_t dir) {
    static const uint8_t modes[] = {
        DMM_MODE_AC_HI_CURR,
        DMM_MODE_DC_HI_CURR,
        DMM_MODE_AC_LO_CURR,
        DMM_MODE_DC_LO_CURR,
    };
    uint8_t idx = 0;
    uint8_t found = 0;

    for (uint8_t i = 0; i < (uint8_t)sizeof(modes); ++i) {
        if (ui.dmm_mode == modes[i]) {
            idx = i;
            found = 1;
            break;
        }
    }

    if (!found) {
        idx = 0;
    } else if (dir > 0) {
        idx = (uint8_t)((idx + 1u) % (uint8_t)sizeof(modes));
    } else {
        idx = idx == 0 ? (uint8_t)(sizeof(modes) - 1u) : (uint8_t)(idx - 1u);
    }

    ui.dmm_mode = modes[idx];
    ui.auto_range = 0;
    dmm_apply_selected_mode();
}

void dmm_step_group(uint8_t first, uint8_t count, int8_t dir) {
    if (first == DMM_MODE_DIODE) {
        dmm_step_diode_group(dir);
        return;
    }
    if (first == DMM_MODE_LIVE) {
        dmm_step_live_group(dir);
        return;
    }
    if (first == DMM_MODE_AC_HI_CURR) {
        dmm_step_current_group(dir);
        return;
    }

    if (ui.dmm_mode < first || ui.dmm_mode >= (uint8_t)(first + count)) {
        ui.dmm_mode = first;
    } else if (dir > 0) {
        ui.dmm_mode = (uint8_t)(first + (uint8_t)((ui.dmm_mode - first + 1u) % count));
    } else {
        ui.dmm_mode = ui.dmm_mode == first ? (uint8_t)(first + count - 1u) : (uint8_t)(ui.dmm_mode - 1u);
    }
    ui.auto_range = 0;
    dmm_apply_selected_mode();
}

void dmm_step_all_modes(int8_t dir) {
    static const uint8_t modes[] = {
        DMM_MODE_DCV,
        DMM_MODE_ACV,
        DMM_MODE_RES,
        DMM_MODE_DIODE,
        DMM_MODE_CAP,
        DMM_MODE_LIVE,
        DMM_MODE_TEMP,
        DMM_MODE_AC_HI_CURR,
        DMM_MODE_DC_HI_CURR,
        DMM_MODE_AC_LO_CURR,
        DMM_MODE_DC_LO_CURR,
    };
    uint8_t idx = 0;
    uint8_t found = 0;

    for (uint8_t i = 0; i < (uint8_t)sizeof(modes); ++i) {
        if (ui.dmm_mode == modes[i]) {
            idx = i;
            found = 1;
            break;
        }
    }

    if (!found) {
        idx = 0;
    } else if (dir > 0) {
        idx = (uint8_t)((idx + 1u) % (uint8_t)sizeof(modes));
    } else {
        idx = idx == 0 ? (uint8_t)(sizeof(modes) - 1u) : (uint8_t)(idx - 1u);
    }

    ui.dmm_mode = modes[idx];
    ui.auto_range = 0;
    dmm_apply_selected_mode();
}


// ---------------------------------------------------------------------------
// Keys on the multimeter screen (dispatched by ui_keys.c)
// ---------------------------------------------------------------------------

// F1..F4 step through a group of related functions each.
void dmm_on_softkey(uint8_t index) {
    static const uint8_t groups[4][2] = {
        {DMM_MODE_DCV, 3},          // DC V, AC V, ohms
        {DMM_MODE_DIODE, 2},        // diode / continuity, capacitance
        {DMM_MODE_LIVE, 2},         // live wire, temperature
        {DMM_MODE_AC_HI_CURR, 4},   // the four current ranges
    };
    dmm_step_group(groups[index & 3u][0], groups[index & 3u][1], 1);
    ui_render_local_change();
}

void dmm_on_ok(void) {
    dmm_toggle_hold();
    ui_render_local_change();
}

void dmm_on_auto(void) {
    ui.dmm_mode = DMM_MODE_AUTO;
    ui.auto_range = 1;
    dmm_hold_active = 0;
    dmm_rel_active = 0;
    dmm_range_unlock();
    dmm_stats_reset();
    dmm_set_mode(DMM_MODE_AUTO);
    ui_settings.dmm_mode = DMM_MODE_AUTO;
    settings_note(&ui_settings);
    ui_render_local_change();
}

void dmm_on_save(void) {
    dmm_toggle_relative();
    ui_render_local_change();
}

// CH1 locks the range, CH2 restarts the statistics and the break counter.
void dmm_on_channel(uint8_t ch) {
    if (ch == 1u) {
        dmm_toggle_range_lock();
    } else {
        dmm_stats_reset();
        dmm_cont_catch_reset(&dmm_catch);
    }
    ui_render_local_change();
}

// Arrows step within the current function group.
void dmm_on_adjust(int8_t dir, uint8_t repeat) {
    uint8_t first = dmm_group_first(ui.dmm_mode);
    (void)repeat;
    dmm_step_group(first, dmm_group_count(first), dir);
}


// ---------------------------------------------------------------------------
// Engineering extras: deviation from the REL reference in %, component
// sorting against a tolerance, the nearest E24/E96 resistor value with its
// colour code and the intermittent-continuity catcher (dmm_tools.c).
// ---------------------------------------------------------------------------

uint8_t dmm_tol_step;   // dmm_tol_centi_pct() step, 0 = sorting off
static uint8_t dmm_sort_last;
static char dmm_dev_text[10];
static char dmm_tol_text[6];
static char dmm_e24_text[8];
static char dmm_e96_text[8];
static uint8_t dmm_bands[ESERIES_BANDS_MAX];

static uint8_t dmm_rel_deviation(int32_t *centi_pct) {
    if (!dmm_rel_active || dmm_hold_active || !dmm_has_real_numeric_reading() ||
        !text_equal(dmm_live_display_unit(), dmm_rel_unit)) {
        return 0;
    }
    return dmm_rel_percent(dmm_value_fixed_units(), dmm_rel_ref_fixed, centi_pct);
}

uint8_t dmm_sort_now(void) {
    int32_t pct;
    if (!dmm_rel_deviation(&pct)) {
        return DMM_SORT_NONE;
    }
    return (uint8_t)dmm_sort_verdict(pct, dmm_tol_centi_pct(dmm_tol_step));
}

static uint8_t dmm_eseries(uint8_t series, eseries_match_t *m) {
    meter_unit_t unit;
    if ((ui.dmm_mode != DMM_MODE_RES && ui.dmm_mode != DMM_MODE_AUTO) || dmm_hold_active ||
        !dmm_has_real_numeric_reading() || !meter_unit_parse(dmm_unit_text(), &unit) ||
        unit.kind != METER_KIND_OHM) {
        return 0;
    }
    return eseries_nearest(series, dmm_value_fixed_units(), unit.exp3, m);
}

uint8_t dmm_eseries_text(char e24[8], char e96[8]) {
    eseries_match_t m;
    if (!dmm_eseries(ESERIES_E24, &m)) {
        return 0;
    }
    eseries_format(&m, ESERIES_E24, e24);
    (void)dmm_eseries(ESERIES_E96, &m);
    eseries_format(&m, ESERIES_E96, e96);
    return 1;
}

uint16_t dmm_breaks(uint8_t *armed) {
    *armed = (uint8_t)(ui.dmm_mode == DMM_MODE_DIODE && dmm_catch.armed);
    return dmm_catch.breaks;
}

// Every new reading: one beep when a part enters the tolerance band, and the
// continuity catcher in the diode / continuity function.
void dmm_tools_update(void) {
    uint8_t sort = dmm_sort_now();
    if (sort == DMM_SORT_PASS && dmm_sort_last != DMM_SORT_PASS) {
        beep_preview_requested = 1;
    }
    dmm_sort_last = sort;
    if (ui.dmm_mode == DMM_MODE_DIODE && dmm_reading_is_real() && !dmm_hold_active) {
        (void)dmm_cont_catch_step(&dmm_catch, dmm_diode_continuity_active());
    }
}

void dmm_tol_set_step(uint8_t step) {
    dmm_tol_step = step < DMM_TOL_COUNT ? step : 0u;
    dmm_sort_last = DMM_SORT_NONE;
}

// Left / right with REL on: the sorting tolerance instead of the function.
uint8_t dmm_tol_adjust(int8_t dir) {
    if (!dmm_rel_active) {
        return 0;
    }
    dmm_tol_set_step((uint8_t)((dmm_tol_step + DMM_TOL_COUNT + (dir > 0 ? 1 : -1)) % DMM_TOL_COUNT));
    return 1;
}

void dmm_tools_build_view(scr_dmm_view_t *v) {
    int32_t pct;
    eseries_match_t m;

    v->dev_valid = dmm_rel_deviation(&pct);
    if (v->dev_valid) {
        dmm_format_percent(pct, dmm_dev_text);
    }
    v->dev = dmm_dev_text;
    v->tol = 0;
    if (dmm_tol_step) {
        dmm_tol_format(dmm_tol_step, dmm_tol_text);
        v->tol = dmm_tol_text;
    }
    v->sort = v->dev_valid ? dmm_sort_now() : (uint8_t)DMM_SORT_NONE;
    v->tol_hint = dmm_rel_active;
    v->eseries_valid = dmm_eseries_text(dmm_e24_text, dmm_e96_text);
    v->e24 = dmm_e24_text;
    v->e96 = dmm_e96_text;
    v->band_count = 0;
    if (v->eseries_valid && dmm_eseries(ESERIES_E24, &m)) {
        for (uint8_t i = 0; i < m.band_count; ++i) {
            dmm_bands[i] = m.bands[i];
        }
        v->band_count = m.band_count;
    }
    v->bands = dmm_bands;
    v->breaks = dmm_breaks(&v->breaks_valid);
}


// ---------------------------------------------------------------------------
// Data logger: the shown reading every interval into LOG_nn.CSV
// ---------------------------------------------------------------------------

enum { DMM_LOG_DEFAULT_INTERVAL_S = 1 };

static dmm_log_t dmm_logger;

static uint8_t dmm_log_render(uint32_t offset, uint8_t *dst, uint16_t len) {
    return dmm_log_csv_render(&dmm_logger, offset, dst, len);
}

static uint8_t dmm_log_save(void) {
    uint32_t size;
    uint8_t ok;

    if (!dmm_logger.count) {
        return 1;
    }
    size = dmm_log_csv_size(&dmm_logger, FIRMWARE_VERSION_TEXT);
    ok = usb_msc_store_file("LOG_", "CSV", size, dmm_log_render);
    if (ok) {
        dmm_log_saved(&dmm_logger);
    }
    return ok;
}

static void dmm_log_overlay(uint8_t state) {
    ui.screenshot_state = state;
    ui.screenshot_title = 1;
    ui.screenshot_overlay_ms = SCREENSHOT_OVERLAY_MS;
}

uint8_t dmm_log_active(void) {
    return dmm_logger.active;
}

uint8_t dmm_log_begin(uint16_t interval_s) {
    if (ui.mode != UI_MODE_DMM) {
        return 0;
    }
    dmm_log_start(&dmm_logger, interval_s ? interval_s : DMM_LOG_DEFAULT_INTERVAL_S, ui.dmm_mode);
    dmm_log_overlay(SCREENSHOT_STATE_RECORDING);
    return 1;
}

uint8_t dmm_log_end(void) {
    uint8_t ok;

    if (!dmm_logger.active) {
        return 1;
    }
    dmm_log_stop(&dmm_logger);
    dmm_log_overlay(SCREENSHOT_STATE_SAVING);
    ok = dmm_log_save();
    if (!ok) {
        dmm_logger.count = 0;   // nothing else can be done with the samples
    }
    dmm_log_overlay(ok ? SCREENSHOT_STATE_OK : SCREENSHOT_STATE_ERROR);
    return ok;
}

void dmm_log_toggle(void) {
    if (dmm_logger.active) {
        (void)dmm_log_end();
    } else {
        (void)dmm_log_begin(DMM_LOG_DEFAULT_INTERVAL_S);
    }
    ui_render();
}

void dmm_log_service(uint32_t elapsed_ms) {
    uint8_t shown;

    if (!dmm_logger.active) {
        return;
    }
    // A recording keeps the meter awake.
    ui.sleep_ms = 0;
    ui.sleep_due = 0;
    if (!dmm_log_tick(&dmm_logger, elapsed_ms)) {
        return;
    }
    shown = (uint8_t)(ui.mode == UI_MODE_DMM && ui.overlay == UI_OVERLAY_NONE &&
                      ((dmm_has_reading() && dmm_reading_is_real()) || dmm_hold_active));
    if (dmm_log_add(&dmm_logger, shown ? dmm_display_value() : "",
                    shown && text_is_number(dmm_display_value()) ? dmm_display_unit() : "")) {
        if (!dmm_log_save()) {
            dmm_log_stop(&dmm_logger);   // drive busy or full: stop rather than lose more
            dmm_logger.count = 0;
            dmm_log_overlay(SCREENSHOT_STATE_ERROR);
            ui_render();
        }
    }
}

void dmm_log_status(uint8_t *active, uint16_t *interval_s, uint32_t *samples, uint16_t *files) {
    *active = dmm_logger.active;
    *interval_s = dmm_logger.interval_s;
    *samples = dmm_logger.first_index + dmm_logger.count;
    *files = dmm_logger.files;
}
