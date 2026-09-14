#pragma once

#include <stdint.h>

// The FPGA bitstream is stored run-length encoded (see tools/bitstream_rle.py)
// and generated into the build directory from fpga/bitstream_*.bin.
extern const uint8_t fpga_bitstream_rle[];
extern const unsigned int fpga_bitstream_rle_len;
extern const unsigned int fpga_bitstream_len;   // decoded length in bytes

typedef struct {
    const uint8_t *p;
    const uint8_t *end;
    uint16_t left;   // bytes remaining in the current block
    uint8_t is_run;
    uint8_t value;
} fpga_rle_t;

void fpga_rle_init(fpga_rle_t *it);
uint8_t fpga_rle_next(fpga_rle_t *it);
