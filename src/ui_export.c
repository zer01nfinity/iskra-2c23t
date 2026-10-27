// Waveform CSV export and screenshots.
#include "ui_internal.h"

static char csv_header[CSV_HEADER_MAX];
static uint16_t csv_header_len;
static uint32_t csv_sample_ns;

static void csv_put_u32(char *dst, uint8_t width, uint32_t value, char pad) {
    for (int8_t i = (int8_t)(width - 1u); i >= 0; --i) {
        dst[i] = (char)('0' + value % 10u);
        value /= 10u;
        if (!value) {
            for (int8_t j = (int8_t)(i - 1); j >= 0; --j) {
                dst[j] = pad;
            }
            return;
        }
    }
}

static void csv_put_mv(char *dst, int32_t mv) {
    uint32_t mag = mv < 0 ? (uint32_t)(-mv) : (uint32_t)mv;
    uint8_t digits = 1;
    uint32_t t = mag;
    while (t >= 10u) {
        t /= 10u;
        ++digits;
    }
    for (uint8_t i = 0; i < 8u; ++i) {
        dst[i] = ' ';
    }
    csv_put_u32(&dst[8u - digits], digits, mag, '0');
    if (mv < 0 && digits < 8u) {
        dst[7u - digits] = '-';
    }
}

static void csv_header_append(const char *text) {
    while (*text && csv_header_len < CSV_HEADER_MAX - 1u) {
        csv_header[csv_header_len++] = *text++;
    }
}

static void csv_header_append_u32(uint32_t value) {
    char buf[11];
    scope_format_u32(buf, value);
    csv_header_append(buf);
}

uint8_t scope_csv_prepare(void) {
    if (ui.mode != UI_MODE_SCOPE || !scope_frame_valid || scope_slow_roll_active()) {
        return 0;
    }
    csv_sample_ns = scope_sample_period_ns();
    csv_header_len = 0;
    csv_header_append("# OpenScope F2C23T waveform " FIRMWARE_VERSION_TEXT "\r\n# sample_ns=");
    csv_header_append_u32(csv_sample_ns);
    csv_header_append(" ch1_mV_div=");
    csv_header_append_u32(scope_vdiv_mv_for_channel(0));
    csv_header_append(" ch2_mV_div=");
    csv_header_append_u32(scope_vdiv_mv_for_channel(1));
    csv_header_append(" window_start=");
    csv_header_append_u32(scope_capture_window_start());
    csv_header_append("\r\nindex,time_us,ch1_mV,ch2_mV\r\n");
    return 1;
}

uint32_t scope_csv_size(void) {
    return (uint32_t)csv_header_len + (uint32_t)SCOPE_SAMPLE_COUNT * CSV_ROW_LEN;
}

static void scope_csv_row(uint16_t index, char row[CSV_ROW_LEN]) {
    uint32_t whole = (uint32_t)index * (csv_sample_ns / 1000u);
    uint32_t part = (uint32_t)index * (csv_sample_ns % 1000u);
    whole += part / 1000u;
    csv_put_u32(&row[0], 4, index, ' ');
    row[4] = ',';
    csv_put_u32(&row[5], 9, whole, ' ');
    row[14] = '.';
    csv_put_u32(&row[15], 3, part % 1000u, '0');
    row[18] = ',';
    csv_put_mv(&row[19], scope_ch_enabled[0] ? scope_raw_delta_mv(0, scope_samples[index * 2u]) : 0);
    row[27] = ',';
    csv_put_mv(&row[28], scope_ch_enabled[1] ? scope_raw_delta_mv(1, scope_samples[index * 2u + 1u]) : 0);
    row[36] = '\r';
    row[37] = '\n';
}

uint8_t scope_csv_render(uint32_t offset, uint8_t *dst, uint16_t len) {
    char row[CSV_ROW_LEN];
    uint32_t cached_row = 0xFFFFFFFFu;

    for (uint16_t i = 0; i < len; ++i, ++offset) {
        if (offset < csv_header_len) {
            dst[i] = (uint8_t)csv_header[offset];
            continue;
        }
        uint32_t data = offset - csv_header_len;
        uint32_t r = data / CSV_ROW_LEN;
        if (r >= SCOPE_SAMPLE_COUNT) {
            dst[i] = 0;
            continue;
        }
        if (r != cached_row) {
            scope_csv_row((uint16_t)r, row);
            cached_row = r;
        }
        dst[i] = (uint8_t)row[data % CSV_ROW_LEN];
    }
    return 1;
}

void capture_screenshot_now(void) {
    uint8_t ok;

    ui.screenshot_state = SCREENSHOT_STATE_SAVING;
    ui.screenshot_overlay_ms = SCREENSHOT_OVERLAY_MS;
    draw_screenshot_overlay(C_BG);

    ok = usb_msc_store_screenshot();
    if (ok && scope_csv_prepare()) {
        ok = usb_msc_store_file("WAV_", "CSV", scope_csv_size(), scope_csv_render);
    }
    ui.screenshot_state = ok ? SCREENSHOT_STATE_OK : SCREENSHOT_STATE_ERROR;
    ui.screenshot_overlay_ms = SCREENSHOT_OVERLAY_MS;
    ui_render();
}
