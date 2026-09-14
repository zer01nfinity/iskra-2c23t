#include "fpga_bitstream.h"

// Streaming decoder for the RLE format produced by tools/bitstream_rle.py:
//   h <  0x80 : literal block of (h + 1) bytes
//   h >= 0x80 : next byte repeated (h - 0x80 + 2) times

void fpga_rle_init(fpga_rle_t *it) {
    it->p = fpga_bitstream_rle;
    it->end = fpga_bitstream_rle + fpga_bitstream_rle_len;
    it->left = 0;
    it->is_run = 0;
    it->value = 0;
}

uint8_t fpga_rle_next(fpga_rle_t *it) {
    if (it->left == 0) {
        uint8_t h;
        if (it->p >= it->end) {
            return 0xFFu;   // past the end: pad like an idle SPI line
        }
        h = *it->p++;
        if (h >= 0x80u) {
            it->is_run = 1;
            it->left = (uint16_t)(h - 0x80u + 2u);
            it->value = *it->p++;
        } else {
            it->is_run = 0;
            it->left = (uint16_t)(h + 1u);
        }
    }
    --it->left;
    if (it->is_run) {
        return it->value;
    }
    return *it->p++;
}
