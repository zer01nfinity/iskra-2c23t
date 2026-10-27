#pragma once

// Bounded C-string helpers shared by the UI, the multimeter driver and the
// screen renderers (no libc in the firmware). `max` is the destination size
// including the terminator; NULL sources count as empty.

#include <stdint.h>

uint8_t text_len(const char *s);
void text_copy(char *dst, const char *src, uint8_t max);
void text_append(char *dst, const char *src, uint8_t max);
uint8_t text_equal(const char *a, const char *b);
// 1 for an optionally negative decimal like "12", "-0.5", "3.30".
uint8_t text_is_number(const char *s);
// Decimal digits of `value`; `out` needs 11 bytes.
void text_u32(char *out, uint32_t value);
// Copies `src` with capitalised units after a number shown in their usual case:
// "500US" -> "500µs" (UTF-8), "-87MV" -> "-87mV", "1.2KHZ" -> "1.2kHz".
void text_pretty_units(char *dst, const char *src, uint8_t max);
