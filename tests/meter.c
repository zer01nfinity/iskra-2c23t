#include <limits.h>
#include "../src/meter.c"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void expect_format(int32_t fixed, uint8_t dec, const char *want) {
    char out[12];
    meter_format(fixed, dec, out);
    if (strcmp(out, want) != 0) {
        printf("format(%d, %u) = '%s', want '%s'\n", fixed, dec, out, want);
        assert(0);
    }
}

static void test_format_and_convert(void) {
    expect_format(123450, 3, "12.345");
    expect_format(123450, 1, "12.3");
    expect_format(123460, 1, "12.3");
    expect_format(123500, 1, "12.4");
    expect_format(-5, 4, "-0.0005");
    expect_format(0, 0, "0");
    expect_format(10000, 0, "1");
    expect_format(-123450, 2, "-12.35");

    int32_t v;
    assert(meter_convert(12345, 0, -1, &v) && v == 12345000);   // 1.2345 V -> 1234.5 mV
    assert(meter_convert(12345, -1, 0, &v) && v == 12);         // 1.2345 mV -> 0.0012 V
    assert(!meter_convert(99990000, 0, -1, &v));               // overflow is reported
    assert(meter_text_decimals("12.345") == 3 && meter_text_decimals("1234") == 0);
}

static void test_range_lock(void) {
    meter_range_t r = {0};
    char out[12];
    assert(meter_range_lock(&r, "1.234", "V"));
    assert(r.decimals == 3 && r.unit.kind == METER_KIND_VOLT && r.unit.exp3 == 0);
    assert(meter_range_render(&r, 54320, "V", out) && !strcmp(out, "5.432"));
    // chip autoranged to mV: still shown in the locked volts range
    assert(meter_range_render(&r, 1234000, "MV", out) && !strcmp(out, "0.123"));
    // beyond 9.999 V the locked range overloads
    assert(meter_range_render(&r, 123400, "V", out) && !strcmp(out, "OL"));
    assert(meter_range_render(&r, -123400, "V", out) && !strcmp(out, "-OL"));
    // different quantity cannot be shown
    assert(!meter_range_render(&r, 1000, "OHM", out));

    meter_range_t mv = {0};
    assert(meter_range_lock(&mv, "123.4", "MV"));
    assert(meter_range_render(&mv, 4567, "V", out) && !strcmp(out, "456.7"));   // 0.4567 V
    assert(meter_range_render(&mv, 23400, "V", out) && !strcmp(out, "OL"));     // 2.34 V > 999.9 mV
}

static void test_stats(void) {
    meter_stats_t s = {0};
    char out[12];
    meter_stats_add(&s, 123000, "MV", 1);   // 12.3 mV
    meter_stats_add(&s, 124000, "MV", 1);   // 12.4 mV
    assert(s.count == 2 && s.unit.exp3 == -1);
    meter_stats_format(&s, 0, out);
    assert(!strcmp(out, "12.3"));
    // autorange to volts: history moves into V, nothing resets
    meter_stats_add(&s, 12340, "V", 3);     // 1.234 V
    assert(s.count == 3 && s.unit.exp3 == 0);
    meter_stats_format(&s, 0, out);
    assert(!strcmp(out, "0.0123"));
    meter_stats_format(&s, 2, out);
    assert(!strcmp(out, "1.2340"));
    // later mV samples are folded into V
    meter_stats_add(&s, 100000, "MV", 1);   // 10.0 mV
    meter_stats_format(&s, 0, out);
    assert(!strcmp(out, "0.0100"));
    // a different quantity restarts
    meter_stats_add(&s, 10000, "OHM", 0);
    assert(s.count == 1 && s.unit.kind == METER_KIND_OHM);
    meter_stats_reset(&s);
    assert(!s.valid);

    // negative readings: min is the most negative value
    meter_stats_add(&s, -50000, "V", 3);
    meter_stats_add(&s, 20000, "V", 3);
    meter_stats_format(&s, 0, out);
    assert(!strcmp(out, "-5.000"));
    meter_stats_format(&s, 1, out);
    assert(!strcmp(out, "-1.500"));
}

static void test_db(void) {
    int32_t cdb;
    char out[12];
    assert(meter_db(10000, "V", 1000000, &cdb) && cdb == 0);          // 1 V = 0 dBV
    assert(meter_db(7750, "V", 775000, &cdb) && cdb == 0);            // 0.775 V = 0 dBu
    assert(meter_db(1000000, "MV", 1000000, &cdb) && cdb == -2000);   // 100 mV = -20 dBV
    assert(meter_db(1225000, "V", 1000000, &cdb));                    // 122.5 V
    assert(abs(cdb - (int32_t)lround(2000.0 * log10(122.5))) <= 1);
    meter_format_db(-2000, out);
    assert(!strcmp(out, "-20.00"));
    meter_format_db(301, out);
    assert(!strcmp(out, "+3.01"));
    assert(!meter_db(0, "V", 1000000, &cdb));
    assert(!meter_db(10000, "A", 1000000, &cdb));
    for (int32_t mv = 1; mv < 1000000; mv = mv * 3 + 7) {
        double volts = (mv * 10 / 10000.0) / 1000.0;   // fixed = mv*10 in mV units
        double want = 20.0 * log10(volts / 0.775);
        assert(meter_db(mv * 10, "MV", 775000, &cdb));
        assert(fabs(cdb / 100.0 - want) < 0.02);
    }
}

static void test_diodes(void) {
    assert(meter_diode_class(500, "V") == METER_DIODE_SHORT);      // 0.05 V
    assert(meter_diode_class(2500, "V") == METER_DIODE_SCHOTTKY);  // 0.25 V
    assert(meter_diode_class(6200, "V") == METER_DIODE_SILICON);   // 0.62 V
    assert(meter_diode_class(12000, "V") == METER_DIODE_DOUBLE);   // 1.2 V
    assert(meter_diode_class(19000, "V") == METER_DIODE_LED);      // 1.9 V
    assert(meter_diode_class(3200000, "MV") == METER_DIODE_SCHOTTKY);   // 320 mV
    assert(meter_diode_class(500, "OHM") == METER_DIODE_NONE);
    assert(meter_diode_class(4499, "V") == METER_DIODE_SCHOTTKY && meter_diode_class(4500, "V") == METER_DIODE_SILICON);
    assert(meter_diode_class(36000, "V") == METER_DIODE_HIGH);
    // hysteresis: a reading wobbling around 0.45 V keeps its class
    assert(meter_diode_class_hyst(METER_DIODE_SCHOTTKY, 4550, "V") == METER_DIODE_SCHOTTKY);   // 455 mV
    assert(meter_diode_class_hyst(METER_DIODE_SCHOTTKY, 4900, "V") == METER_DIODE_SILICON);    // 490 mV
    assert(meter_diode_class_hyst(METER_DIODE_SILICON, 4450, "V") == METER_DIODE_SILICON);     // 445 mV
    assert(meter_diode_class_hyst(METER_DIODE_SILICON, 4000, "V") == METER_DIODE_SCHOTTKY);    // 400 mV
    assert(meter_diode_class_hyst(METER_DIODE_SHORT, 1200, "V") == METER_DIODE_SHORT);         // 120 mV
    assert(meter_diode_class_hyst(METER_DIODE_LED, 36200, "V") == METER_DIODE_LED);
    assert(meter_diode_class_hyst(METER_DIODE_HIGH, 35800, "V") == METER_DIODE_HIGH);
    assert(meter_diode_class_hyst(METER_DIODE_HIGH, 20000, "V") == METER_DIODE_LED);
    assert(meter_diode_class_hyst(METER_DIODE_NONE, 4550, "V") == METER_DIODE_SILICON);
    assert(meter_diode_class_hyst(METER_DIODE_SILICON, 500, "OHM") == METER_DIODE_NONE);
    assert(meter_diode_tone_hz(METER_DIODE_SCHOTTKY) > meter_diode_tone_hz(METER_DIODE_SILICON));
    assert(meter_diode_tone_hz(METER_DIODE_SILICON) > meter_diode_tone_hz(METER_DIODE_LED));
    assert(meter_diode_tone_hz(METER_DIODE_SHORT) == 0);
}

static void test_format_extremes(void) {
    char out[12];
    meter_format(INT32_MIN, 0, out);
    assert(strlen(out) < sizeof(out) && out[0] == '-');
    meter_format(INT32_MAX, 4, out);
    assert(strlen(out) < sizeof(out));
    meter_format(-2147483000, 4, out);
    assert(strlen(out) < sizeof(out) && !strcmp(out, "-9999.9999"));
    meter_format(-12345, 4, out);
    assert(!strcmp(out, "-1.2345"));
}

// One chirp per newly connected diode, never over the continuity beeper.
static void test_chirp(void) {
    meter_chirp_t st = {0};
    uint8_t on;
    unsigned tones = 0, restores = 0, sounding_ms = 0;
    for (unsigned t = 0; t < 1000; t += 20) {
        uint16_t c = meter_chirp_step(&st, METER_DIODE_SILICON, 0, 20, &on);
        if (c == METER_CHIRP_RESTORE) ++restores;
        else if (c) { ++tones; assert(c == meter_diode_tone_hz(METER_DIODE_SILICON)); assert(t + 20 >= METER_CHIRP_STABLE_MS); }
        if (on) sounding_ms += 20;
    }
    assert(tones == 1 && restores == 1 && sounding_ms >= METER_CHIRP_MS && sounding_ms <= METER_CHIRP_MS + 20);

    // a different diode is announced again; the open probes are silent
    for (unsigned t = 0; t < 400; t += 20) (void)meter_chirp_step(&st, METER_DIODE_NONE, 0, 20, &on);
    tones = 0;
    for (unsigned t = 0; t < 400; t += 20) if (meter_chirp_step(&st, METER_DIODE_LED, 0, 20, &on) == meter_diode_tone_hz(METER_DIODE_LED)) ++tones;
    assert(tones == 1);

    // while the continuity beeper sounds, no chirp
    meter_chirp_t quiet = {0};
    for (unsigned t = 0; t < 400; t += 20) {
        assert(meter_chirp_step(&quiet, METER_DIODE_SHORT, 1, 20, &on) == 0 && !on);
    }
    // a flickering class never settles, so never chirps
    meter_chirp_t flicker = {0};
    for (unsigned t = 0; t < 400; t += 20) {
        uint8_t cls = (t / 20) % 2 ? METER_DIODE_SILICON : METER_DIODE_SCHOTTKY;
        assert(meter_chirp_step(&flicker, cls, 0, 20, &on) == 0);
    }
}

int main(void) {
    test_chirp();
    test_format_extremes();
    test_format_and_convert();
    test_range_lock();
    test_stats();
    test_db();
    test_diodes();
    puts("meter: formatting, range lock, statistics, dB and diode classes passed");
    return 0;
}
