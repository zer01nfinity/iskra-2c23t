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
