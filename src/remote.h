#pragma once

#include <stdint.h>

// Line-based remote-control protocol on the USB virtual serial port.
// See docs/REMOTE.md for the command list. Call remote_poll() from the main loop.
void remote_poll(void);

// Executes one command line and writes the reply through `out`. Exposed for
// host tests; the firmware uses remote_poll().
typedef void (*remote_out_fn_t)(const uint8_t *data, uint16_t len);
void remote_execute(char *line, remote_out_fn_t out);
