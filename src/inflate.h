#pragma once

#include <stdint.h>

// Minimal streaming decoder for raw DEFLATE (RFC 1951) data compressed with a
// window of at most INFLATE_WINDOW bytes (zlib wbits = -9). Every output byte
// is handed to `emit` in order; nothing is buffered except the sliding window.
// Uses about 2 KB of stack and no heap.

enum {
    INFLATE_WINDOW = 512,
};

typedef void (*inflate_emit_fn_t)(uint8_t byte, void *ctx);

typedef enum {
    INFLATE_OK = 0,
    INFLATE_DATA_ERROR = -1,
} inflate_result_t;

// Returns INFLATE_OK and stores the number of produced bytes in *out_len.
int inflate_stream(const uint8_t *src, uint32_t src_len, inflate_emit_fn_t emit, void *ctx, uint32_t *out_len);
