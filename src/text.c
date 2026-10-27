#include "text.h"

uint8_t text_len(const char *s) {
    uint8_t n = 0;
    while (s && s[n]) {
        ++n;
    }
    return n;
}

void text_copy(char *dst, const char *src, uint8_t max) {
    uint8_t i = 0;
    if (!max) {
        return;
    }
    while (src && src[i] && i < (uint8_t)(max - 1u)) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = 0;
}

void text_append(char *dst, const char *src, uint8_t max) {
    uint8_t n = text_len(dst);
    uint8_t i = 0;
    if (!max) {
        return;
    }
    while (src && src[i] && n < (uint8_t)(max - 1u)) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

uint8_t text_equal(const char *a, const char *b) {
    while (*a && *b) {
        if (*a++ != *b++) {
            return 0;
        }
    }
    return *a == *b;
}

void text_u32(char *out, uint32_t value) {
    char tmp[10];
    uint8_t n = 0;
    do {
        tmp[n++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value);
    for (uint8_t i = 0; i < n; ++i) {
        out[i] = tmp[n - 1u - i];
    }
    out[n] = 0;
}

uint8_t text_is_number(const char *s) {
    uint8_t digits = 0;
    if (*s == '-') {
        ++s;
    }
    while (*s >= '0' && *s <= '9') {
        ++s;
        ++digits;
    }
    if (*s == '.') {
        ++s;
        while (*s >= '0' && *s <= '9') {
            ++s;
            ++digits;
        }
    }
    return (uint8_t)(digits && !*s);
}

// Unit spellings written in capitals for the legacy 5x7 font, mapped to their
// proper case. Only whole letter runs that follow a digit or a space are
// touched, so words such as "AUTO", "CH1" or "OFF" stay as they are.
static const char *const unit_caps[][2] = {
    {"MV", "mV"}, {"UV", "\xC2\xB5" "V"}, {"KV", "kV"}, {"MA", "mA"}, {"UA", "\xC2\xB5" "A"},
    {"HZ", "Hz"}, {"KHZ", "kHz"}, {"MHZ", "MHz"},
    {"NS", "ns"}, {"US", "\xC2\xB5" "s"}, {"MS", "ms"}, {"S", "s"},
    {"DB", "dB"}, {"DBV", "dBV"}, {"DEG", "deg"},
};

static uint8_t is_upper(char c) {
    return (uint8_t)(c >= 'A' && c <= 'Z');
}

void text_pretty_units(char *dst, const char *src, uint8_t max) {
    uint8_t n = 0;
    uint8_t i = 0;
    if (!max) {
        return;
    }
    while (src && src[i] && n < (uint8_t)(max - 1u)) {
        char prev = i ? src[i - 1u] : ' ';
        if (is_upper(src[i]) && !is_upper(prev)) {
            uint8_t run = 0;
            const char *repl = 0;
            while (is_upper(src[i + run])) {
                ++run;
            }
            for (uint8_t k = 0; k < (uint8_t)(sizeof(unit_caps) / sizeof(unit_caps[0])); ++k) {
                const char *u = unit_caps[k][0];
                uint8_t m = 0;
                while (m < run && u[m] == src[i + m]) {
                    ++m;
                }
                if (m == run && !u[m]) {
                    repl = unit_caps[k][1];
                    break;
                }
            }
            // a unit needs a number in front of it ("500US"), not a word ("MS" alone)
            if (repl && prev >= '0' && prev <= '9') {
                while (*repl && n < (uint8_t)(max - 1u)) {
                    dst[n++] = *repl++;
                }
            } else {
                for (uint8_t k = 0; k < run && n < (uint8_t)(max - 1u); ++k) {
                    dst[n++] = src[i + k];
                }
            }
            i = (uint8_t)(i + run);
            continue;
        }
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}
