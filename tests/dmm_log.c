// Multimeter data logger: sampling clock, buffer, CSV rendering.
#include "../src/dmm_log.h"
#include "../src/dmm_modes.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static dmm_log_t lg;

// Renders the whole CSV in chunks of `chunk` bytes (like the FAT writer).
static char *csv(uint16_t chunk) {
    uint32_t size = dmm_log_csv_size(&lg, "v-test");
    char *out = calloc(size + 1u, 1);
    for (uint32_t off = 0; off < size; off += chunk) {
        uint16_t n = (uint16_t)(size - off < chunk ? size - off : chunk);
        assert(dmm_log_csv_render(&lg, off, (uint8_t *)out + off, n));
    }
    assert(strlen(out) == size);
    return out;
}

static void test_clock(void) {
    dmm_log_start(&lg, 2, DMM_MODE_DCV);
    assert(lg.active && lg.interval_s == 2);
    assert(dmm_log_tick(&lg, 20));            // first sample right away
    assert(!dmm_log_tick(&lg, 1980));
    assert(dmm_log_tick(&lg, 20));            // 2000 ms after the first
    assert(!dmm_log_tick(&lg, 1990));
    assert(dmm_log_tick(&lg, 30));            // the 20 ms overshoot is kept...
    assert(!dmm_log_tick(&lg, 1970));
    assert(dmm_log_tick(&lg, 10000));         // ...but a long stall gives one sample, not five
    assert(!dmm_log_tick(&lg, 1999));
    dmm_log_stop(&lg);
    assert(!dmm_log_tick(&lg, 100000));

    dmm_log_start(&lg, 0, 99);                // clamped
    assert(lg.interval_s == 1 && lg.mode == 0);
    dmm_log_start(&lg, 60000, DMM_MODE_ACV);
    assert(lg.interval_s == DMM_LOG_INTERVAL_MAX_S);
}

static void test_csv(void) {
    dmm_log_start(&lg, 5, DMM_MODE_DCV);
    assert(!dmm_log_add(&lg, "12.345", "V"));
    assert(!dmm_log_add(&lg, "-0.004", "MV"));
    assert(!dmm_log_add(&lg, "OPEN", "KOHM"));   // a status word gets no unit
    assert(!dmm_log_add(&lg, "", ""));           // no reading
    assert(!dmm_log_add(&lg, "123.456789", "DEG"));   // truncated to 7 characters
    const char *want =
        "# OpenScope F2C23T DMM log v-test, mode DCV, interval 5 s\r\n"
        "index,time_s,value,unit\r\n"
        "0,0,12.345,V\r\n"
        "1,5,-0.004,mV\r\n"
        "2,10,OPEN,\r\n"
        "3,15,,\r\n"
        "4,20,123.456,degC\r\n";
    for (uint16_t chunk = 1; chunk <= 512; chunk = (uint16_t)(chunk * 3u + 1u)) {
        char *got = csv(chunk);
        if (strcmp(got, want)) {
            fprintf(stderr, "chunk %u:\n%s\n", chunk, got);
            assert(0);
        }
        free(got);
    }
    // a seek back (retry of a sector) restarts the renderer
    uint8_t a[16], b[16];
    (void)dmm_log_csv_size(&lg, "v-test");
    dmm_log_csv_render(&lg, 70, a, sizeof(a));
    dmm_log_csv_render(&lg, 10, b, sizeof(b));
    dmm_log_csv_render(&lg, 70, b, sizeof(b));
    assert(!memcmp(a, b, sizeof(a)));
    // past the end: zeros
    uint32_t size = dmm_log_csv_size(&lg, "v-test");
    dmm_log_csv_render(&lg, size, a, 4);
    assert(a[0] == 0 && a[3] == 0);
}

static void test_files_continue(void) {
    dmm_log_start(&lg, 1, DMM_MODE_RES);
    for (uint16_t i = 0; i + 1u < DMM_LOG_CAPACITY; ++i) {
        assert(!dmm_log_add(&lg, "1.000", "KOHM"));
    }
    assert(dmm_log_add(&lg, "1.000", "KOHM"));   // now full: save
    assert(dmm_log_add(&lg, "2.000", "KOHM"));   // refused while full
    assert(lg.count == DMM_LOG_CAPACITY);
    dmm_log_saved(&lg);
    assert(lg.count == 0 && lg.files == 1 && lg.first_index == DMM_LOG_CAPACITY);
    assert(!dmm_log_add(&lg, "3.000", "KOHM"));
    char *got = csv(64);
    char row[64];
    snprintf(row, sizeof(row), "\r\n%u,%u,3.000,kOhm\r\n", DMM_LOG_CAPACITY, DMM_LOG_CAPACITY);
    assert(strstr(got, "mode RES, interval 1 s") && strstr(got, row));
    free(got);
    assert(sizeof(dmm_log_sample_t) == 8);
}

int main(void) {
    test_clock();
    test_csv();
    test_files_continue();
    printf("dmm_log: ok\n");
    return 0;
}
