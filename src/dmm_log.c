#include "dmm_log.h"

#include "dmm_modes.h"
#include "text.h"

#include <stdint.h>

// Driver unit tokens and the names written to the CSV.
static const char *const unit_tokens[] = {
    "", "V", "MV", "A", "MA", "UA", "OHM", "KOHM", "MOHM", "F", "MF", "UF", "NF", "DEG",
};
static const char *const unit_names[] = {
    "", "V", "mV", "A", "mA", "uA", "Ohm", "kOhm", "MOhm", "F", "mF", "uF", "nF", "degC",
};

#define DMM_LOG_MODE_NAME(id, name) name,
static const char *const mode_names[DMM_MODE_COUNT] = {DMM_MODE_LIST(DMM_LOG_MODE_NAME)};
#undef DMM_LOG_MODE_NAME

enum { CUR_HEADER = 0xFFFFu };

static uint8_t unit_index(const char *unit) {
    for (uint8_t i = 1; i < (uint8_t)(sizeof(unit_tokens) / sizeof(unit_tokens[0])); ++i) {
        if (text_equal(unit, unit_tokens[i])) {
            return i;
        }
    }
    return 0;
}

void dmm_log_start(dmm_log_t *log, uint16_t interval_s, uint8_t mode) {
    if (interval_s < 1u) {
        interval_s = 1u;
    } else if (interval_s > DMM_LOG_INTERVAL_MAX_S) {
        interval_s = DMM_LOG_INTERVAL_MAX_S;
    }
    log->active = 1;
    log->mode = mode < DMM_MODE_COUNT ? mode : 0u;
    log->interval_s = interval_s;
    log->count = 0;
    log->files = 0;
    log->first_index = 0;
    log->elapsed_ms = 0;
    log->first_due = 1;
}

void dmm_log_stop(dmm_log_t *log) {
    log->active = 0;
}

uint8_t dmm_log_tick(dmm_log_t *log, uint32_t elapsed_ms) {
    uint32_t period = (uint32_t)log->interval_s * 1000u;

    if (!log->active) {
        return 0;
    }
    if (log->first_due) {
        log->first_due = 0;
        log->elapsed_ms = 0;
        return 1;
    }
    log->elapsed_ms += elapsed_ms;
    if (log->elapsed_ms < period) {
        return 0;
    }
    // Keep the long-run rate exact, but never queue up missed samples.
    log->elapsed_ms -= period;
    if (log->elapsed_ms >= period) {
        log->elapsed_ms = 0;
    }
    return 1;
}

uint8_t dmm_log_add(dmm_log_t *log, const char *value, const char *unit) {
    dmm_log_sample_t *s;
    uint8_t i = 0;

    if (log->count >= DMM_LOG_CAPACITY) {
        return 1;
    }
    s = &log->samples[log->count++];
    for (; value && value[i] && i < DMM_LOG_VALUE_LEN; ++i) {
        s->value[i] = value[i];
    }
    for (; i < DMM_LOG_VALUE_LEN; ++i) {
        s->value[i] = 0;
    }
    s->unit = text_is_number(value) ? unit_index(unit) : 0u;   // "OPEN", "OL": no unit
    return log->count >= DMM_LOG_CAPACITY;
}

void dmm_log_saved(dmm_log_t *log) {
    log->first_index += log->count;
    log->count = 0;
    ++log->files;
}

// ---- CSV ------------------------------------------------------------------

static void put(char *dst, uint8_t *len, const char *src) {
    while (*src && *len < DMM_LOG_ROW_MAX - 1u) {
        dst[(*len)++] = *src++;
    }
}

static void put_u32(char *dst, uint8_t *len, uint32_t v) {
    char digits[11];
    text_u32(digits, v);
    put(dst, len, digits);
}

// Text of the header (row CUR_HEADER) or of one sample row; returns its length.
static uint8_t render_row(const dmm_log_t *log, uint16_t row, char out[DMM_LOG_ROW_MAX]) {
    uint8_t len = 0;

    if (row == CUR_HEADER) {
        put(out, &len, "# OpenScope F2C23T DMM log ");
        put(out, &len, log->version ? log->version : "");
        put(out, &len, ", mode ");
        put(out, &len, mode_names[log->mode < DMM_MODE_COUNT ? log->mode : 0u]);
        put(out, &len, ", interval ");
        put_u32(out, &len, log->interval_s);
        put(out, &len, " s\r\n");
        return len;
    }
    if (row == CUR_HEADER - 1u) {
        put(out, &len, "index,time_s,value,unit\r\n");
        return len;
    }
    {
        const dmm_log_sample_t *s = &log->samples[row];
        uint32_t index = log->first_index + row;
        char value[DMM_LOG_VALUE_LEN + 1];
        for (uint8_t i = 0; i < DMM_LOG_VALUE_LEN; ++i) {
            value[i] = s->value[i];
        }
        value[DMM_LOG_VALUE_LEN] = 0;
        put_u32(out, &len, index);
        put(out, &len, ",");
        put_u32(out, &len, index * log->interval_s);
        put(out, &len, ",");
        put(out, &len, value);
        put(out, &len, ",");
        put(out, &len, unit_names[s->unit < sizeof(unit_names) / sizeof(unit_names[0]) ? s->unit : 0u]);
        put(out, &len, "\r\n");
    }
    return len;
}

// Rows in file order: header line, column names, samples.
static uint16_t row_at(uint16_t n) {
    return n == 0u ? (uint16_t)CUR_HEADER : (n == 1u ? (uint16_t)(CUR_HEADER - 1u) : (uint16_t)(n - 2u));
}

uint32_t dmm_log_csv_size(dmm_log_t *log, const char *version) {
    char row[DMM_LOG_ROW_MAX];
    uint32_t size = 0;

    log->version = version;
    for (uint16_t n = 0; n < (uint16_t)(log->count + 2u); ++n) {
        size += render_row(log, row_at(n), row);
    }
    log->cur_len = 0;
    log->cur_offset = 0xFFFFFFFFu;   // force a restart on the first render
    return size;
}

uint8_t dmm_log_csv_render(dmm_log_t *log, uint32_t offset, uint8_t *dst, uint16_t len) {
    for (uint16_t i = 0; i < len; ++i, ++offset) {
        if (log->cur_offset == 0xFFFFFFFFu || offset < log->cur_offset) {
            log->cur_row = 0;   // file row number
            log->cur_offset = 0;
            log->cur_len = render_row(log, row_at(0), log->cur_text);
        }
        while (offset >= log->cur_offset + log->cur_len) {
            if (log->cur_row + 1u >= (uint16_t)(log->count + 2u)) {
                break;
            }
            log->cur_offset += log->cur_len;
            ++log->cur_row;
            log->cur_len = render_row(log, row_at(log->cur_row), log->cur_text);
        }
        dst[i] = offset < log->cur_offset + log->cur_len ? (uint8_t)log->cur_text[offset - log->cur_offset] : 0u;
    }
    return 1;
}
