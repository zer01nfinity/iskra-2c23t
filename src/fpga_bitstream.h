#pragma once

#include <stdint.h>

// The FPGA bitstream is stored as raw DEFLATE (see tools/bitstream_pack.py),
// generated into the build directory from fpga/bitstream_*.bin.
extern const uint8_t fpga_bitstream_z[];
extern const unsigned int fpga_bitstream_z_len;
extern const unsigned int fpga_bitstream_len;   // decoded length in bytes

typedef void (*fpga_bitstream_emit_fn_t)(uint8_t byte, void *ctx);

// Decompress the bitstream, handing each byte to `emit` in order.
// Returns 1 when exactly fpga_bitstream_len bytes were produced.
uint8_t fpga_bitstream_stream(fpga_bitstream_emit_fn_t emit, void *ctx);
