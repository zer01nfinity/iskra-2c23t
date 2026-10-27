#pragma once

#include <stdint.h>

enum {
    SCREENSHOT_FILE_SIZE = 153666,
    SCREENSHOT_CLUSTER_COUNT = 301,
};

uint8_t screenshot_render_current(uint32_t offset, uint8_t *dst, uint16_t len);

// Compressed screenshot for the remote protocol (SCREENSHOT:RLE?): "R565",
// width and height as little-endian u16, then the top-down RGB565 pixels
// (little-endian) PackBits-coded per pixel: a header byte h < 0x80 repeats the
// following pixel h + 1 times; h >= 0x80 is followed by h - 0x7F literal pixels.
uint32_t screenshot_rle_size(void);
uint8_t screenshot_rle_render(uint32_t offset, uint8_t *dst, uint16_t len);
