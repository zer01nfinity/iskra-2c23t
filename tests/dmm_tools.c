#include "../src/dmm_tools.c"
#include "../src/text.c"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void expect_str(const char *what, const char *got, const char *want) {
    if (strcmp(got, want) != 0) {
        printf("%s = '%s', want '%s'\n", what, got, want);
        assert(0);
    }
}

static void expect_nearest(uint8_t series, int32_t fixed, int8_t exp3, const char *want, int16_t err_pm) {
    eseries_match_t m;
    char out[8];
    assert(eseries_nearest(series, fixed, exp3, &m));
    eseries_format(&m, series, out);
    expect_str("eseries", out, want);
    if (m.error_pm != err_pm) {
        printf("eseries %s error %d, want %d\n", want, m.error_pm, err_pm);
        assert(0);
    }
}

static void test_eseries(void) {
    eseries_match_t m;

    expect_nearest(ESERIES_E24, 46800, 1, "4.7k", -4);    // 4.68 k -> 4.7 k, -0.4 %
    expect_nearest(ESERIES_E96, 46800, 1, "4.64k", 9);    // 4.68 k -> 4.64 k, +0.9 %
    expect_nearest(ESERIES_E24, 10000, 0, "1", 0);        // 1.0000 ohm
    expect_nearest(ESERIES_E24, 9800000, 0, "1k", -20);   // 980 ohm -> 1 k (next decade)
    expect_nearest(ESERIES_E96, 9800000, 0, "976", 4);
    expect_nearest(ESERIES_E24, 2210000, 0, "220", 5);
    expect_nearest(ESERIES_E96, 2210000, 0, "221", 0);
    expect_nearest(ESERIES_E24, 1000000, 2, "100M", 0);
    expect_nearest(ESERIES_E24, 1500, 0, "0.15", 0);      // 0.15 ohm
    expect_nearest(ESERIES_E96, 102000, 1, "10.2k", 0);
    expect_nearest(ESERIES_E24, 470000, 2, "47M", 0);

    // 4.7 k: yellow violet red gold
    assert(eseries_nearest(ESERIES_E24, 47000, 1, &m));
    assert(m.band_count == 4);
    assert(m.bands[0] == RES_COLOR_YELLOW && m.bands[1] == RES_COLOR_VIOLET);
    assert(m.bands[2] == RES_COLOR_RED && m.bands[3] == RES_COLOR_GOLD);
    // 10.2 k (E96): brown black red red brown
    assert(eseries_nearest(ESERIES_E96, 102000, 1, &m));
    assert(m.band_count == 5);
    assert(m.bands[0] == RES_COLOR_BROWN && m.bands[1] == RES_COLOR_BLACK && m.bands[2] == RES_COLOR_RED);
    assert(m.bands[3] == RES_COLOR_RED && m.bands[4] == RES_COLOR_BROWN);
    // 4.7 ohm: yellow violet gold gold
    assert(eseries_nearest(ESERIES_E24, 47000, 0, &m));
    assert(m.bands[2] == RES_COLOR_GOLD);
    // 0.47 ohm: silver multiplier
    assert(eseries_nearest(ESERIES_E24, 4700, 0, &m));
    assert(m.bands[2] == RES_COLOR_SILVER);

    assert(!eseries_nearest(ESERIES_E24, 0, 0, &m));
    assert(!eseries_nearest(ESERIES_E24, -10000, 0, &m));
    assert(!eseries_nearest(ESERIES_E24, 500, 0, &m));   // 0.05 ohm: the leads
}

static void expect_pct(int32_t value, int32_t ref, const char *want) {
    int32_t c;
    char out[10];
    assert(dmm_rel_percent(value, ref, &c));
    dmm_format_percent(c, out);
    expect_str("percent", out, want);
}

static void test_percent_and_sorting(void) {
    int32_t c;
    char tol[6];

    expect_pct(101230, 100000, "+1.23%");
    expect_pct(99500, 100000, "-0.50%");
    expect_pct(112300, 100000, "+12.3%");
    expect_pct(350000, 100000, "+250%");
    expect_pct(100000, 100000, "+0.00%");
    expect_pct(-110000, -100000, "+10.0%");   // further from zero is "+"
    assert(!dmm_rel_percent(5, 0, &c));
    assert(!dmm_rel_percent(99990000, 1000, &c));

    dmm_tol_format(0, tol);
    expect_str("tol", tol, "OFF");
    dmm_tol_format(1, tol);
    expect_str("tol", tol, "0.5%");
    dmm_tol_format(4, tol);
    expect_str("tol", tol, "5%");
    dmm_tol_format(6, tol);
    expect_str("tol", tol, "20%");
    assert(dmm_tol_centi_pct(DMM_TOL_COUNT) == 0);

    assert(dmm_sort_verdict(123, 0) == DMM_SORT_NONE);
    assert(dmm_sort_verdict(499, 500) == DMM_SORT_PASS);
    assert(dmm_sort_verdict(500, 500) == DMM_SORT_PASS);
    assert(dmm_sort_verdict(501, 500) == DMM_SORT_HIGH);
    assert(dmm_sort_verdict(-501, 500) == DMM_SORT_LOW);
}

static void test_continuity_catcher(void) {
    dmm_cont_catch_t c;
    dmm_cont_catch_reset(&c);

    assert(!dmm_cont_catch_step(&c, 0));   // open before the first short: nothing
    assert(c.breaks == 0 && !c.armed);
    assert(!dmm_cont_catch_step(&c, 1));
    assert(dmm_cont_catch_step(&c, 0));    // dropout
    assert(c.breaks == 1);
    assert(!dmm_cont_catch_step(&c, 0));   // still open: same break
    assert(!dmm_cont_catch_step(&c, 1));
    assert(c.breaks == 1);
    assert(dmm_cont_catch_step(&c, 0));
    assert(!dmm_cont_catch_step(&c, 1));
    assert(c.breaks == 2);
    dmm_cont_catch_reset(&c);
    assert(c.breaks == 0 && !c.armed);
}

static void test_pretty_units(void) {
    char out[16];
    text_pretty_units(out, "500US", sizeof(out));
    expect_str("pretty", out, "500\xC2\xB5" "s");
    text_pretty_units(out, "-87MV", sizeof(out));
    expect_str("pretty", out, "-87mV");
    text_pretty_units(out, "1.25KHZ", sizeof(out));
    expect_str("pretty", out, "1.25kHz");
    text_pretty_units(out, "+20DB", sizeof(out));
    expect_str("pretty", out, "+20dB");
    text_pretty_units(out, "10S", sizeof(out));
    expect_str("pretty", out, "10s");
    text_pretty_units(out, "CH1 AUTO", sizeof(out));
    expect_str("pretty", out, "CH1 AUTO");
    text_pretty_units(out, "MS", sizeof(out));    // a word, not a unit after a number
    expect_str("pretty", out, "MS");
    text_pretty_units(out, "2V", sizeof(out));
    expect_str("pretty", out, "2V");
    text_pretty_units(out, "100MS", 5);           // bounded
    expect_str("pretty", out, "100m");
}

int main(void) {
    test_eseries();
    test_percent_and_sorting();
    test_continuity_catcher();
    test_pretty_units();
    puts("dmm_tools tests passed");
    return 0;
}
