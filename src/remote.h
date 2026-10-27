#pragma once

#include <stdint.h>

// Line-based remote-control protocol on the USB virtual serial port.
// See docs/REMOTE.md for the command list. Call remote_poll() from the main loop.
void remote_poll(void);

// Reply sink; returns 0 when the bytes could not be delivered (host gone),
// which aborts the rest of the reply.
typedef uint8_t (*remote_out_fn_t)(const uint8_t *data, uint16_t len);

// Executes one command line (modified in place) and writes the reply.
void remote_execute(char *line, remote_out_fn_t out);

enum { REMOTE_LINE_MAX = 96 };

typedef struct {
    char buf[REMOTE_LINE_MAX];
    uint8_t len;
    uint8_t overflow;
} remote_line_t;

// Splits incoming bytes into lines and executes each; returns the number of
// lines handled (including "line too long" errors).
uint16_t remote_feed(remote_line_t *st, const uint8_t *data, uint16_t len, remote_out_fn_t out);
void remote_reset(remote_line_t *st);

// MEAS:STREAM: sends one "=<MEAS:ALL? fields>" line if a new reading arrived
// since the last one; returns 1 if it did.
uint8_t remote_stream_poll(remote_out_fn_t out);
void remote_stream_stop(void);

// "2.5k" -> 2500 with scale_digits 0; "3.3V" -> 33 with scale_digits 1 and unit "V".
uint8_t remote_parse_number(const char *s, uint8_t scale_digits, const char *unit, uint32_t *out);
