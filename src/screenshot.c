#include "screenshot.h"

#include "display.h"

#include <stdint.h>

enum {
    SCREENSHOT_BMP_WIDTH = LCD_WIDTH,
    SCREENSHOT_BMP_HEIGHT = LCD_HEIGHT,
    SCREENSHOT_BMP_HEADER_SIZE = 66u,
    SCREENSHOT_BMP_ROW_BYTES = SCREENSHOT_BMP_WIDTH * 2u,
    SCREENSHOT_BMP_IMAGE_BYTES = SCREENSHOT_BMP_ROW_BYTES * SCREENSHOT_BMP_HEIGHT,
};

static uint8_t le32_byte(uint32_t value, uint8_t byte) {
    return (uint8_t)(value >> ((uint32_t)byte * 8u));
}

static uint8_t bmp_header_byte(uint16_t pos) {
    if (pos == 0u) {
        return 'B';
    }
    if (pos == 1u) {
        return 'M';
    }
    if (pos >= 2u && pos < 6u) {
        return le32_byte(SCREENSHOT_FILE_SIZE, (uint8_t)(pos - 2u));
    }
    if (pos >= 6u && pos < 10u) {
        return 0u;
    }
    if (pos >= 10u && pos < 14u) {
        return le32_byte(SCREENSHOT_BMP_HEADER_SIZE, (uint8_t)(pos - 10u));
    }

    pos = (uint16_t)(pos - 14u);
    if (pos < 4u) {
        return le32_byte(40u, (uint8_t)pos);
    }
    if (pos >= 4u && pos < 8u) {
        return le32_byte(SCREENSHOT_BMP_WIDTH, (uint8_t)(pos - 4u));
    }
    if (pos >= 8u && pos < 12u) {
        return le32_byte(SCREENSHOT_BMP_HEIGHT, (uint8_t)(pos - 8u));
    }
    if (pos == 12u) {
        return 1u;
    }
    if (pos == 14u) {
        return 16u;
    }
    if (pos >= 16u && pos < 20u) {
        return le32_byte(3u, (uint8_t)(pos - 16u));
    }
    if (pos >= 20u && pos < 24u) {
        return le32_byte(SCREENSHOT_BMP_IMAGE_BYTES, (uint8_t)(pos - 20u));
    }
    if (pos >= 24u && pos < 28u) {
        return le32_byte(2835u, (uint8_t)(pos - 24u));
    }
    if (pos >= 28u && pos < 32u) {
        return 0u;
    }
    pos = (uint16_t)(pos + 14u);
    if (pos >= 54u && pos < 58u) {
        return le32_byte(0x0000F800u, (uint8_t)(pos - 54u));
    }
    if (pos >= 58u && pos < 62u) {
        return le32_byte(0x000007E0u, (uint8_t)(pos - 58u));
    }
    if (pos >= 62u && pos < 66u) {
        return le32_byte(0x0000001Fu, (uint8_t)(pos - 62u));
    }
    return 0u;
}

static uint16_t bmp_rgb565_pixel(const uint16_t *fb, uint16_t row, uint16_t col) {
    uint16_t src_y = (uint16_t)(SCREENSHOT_BMP_HEIGHT - 1u - row);

    return fb[(uint32_t)src_y * LCD_WIDTH + col];
}

static uint8_t bmp_pixel_byte(const uint16_t *fb, uint16_t row, uint16_t byte_in_row) {
    uint16_t pixel = bmp_rgb565_pixel(fb, row, (uint16_t)(byte_in_row / 2u));

    return (byte_in_row & 1u) ? (uint8_t)(pixel >> 8) : (uint8_t)pixel;
}

static uint8_t bmp_byte(uint32_t offset, const uint16_t *fb) {
    if (offset < SCREENSHOT_BMP_HEADER_SIZE) {
        return bmp_header_byte((uint16_t)offset);
    }

    offset -= SCREENSHOT_BMP_HEADER_SIZE;
    return bmp_pixel_byte(fb,
                          (uint16_t)(offset / SCREENSHOT_BMP_ROW_BYTES),
                          (uint16_t)(offset % SCREENSHOT_BMP_ROW_BYTES));
}

uint8_t screenshot_render_current(uint32_t offset, uint8_t *dst, uint16_t len) {
    const uint16_t *fb = lcd_framebuffer();

    if (!dst || !fb) {
        return 0;
    }
    for (uint16_t i = 0; i < len; ++i) {
        uint32_t pos = offset + i;
        dst[i] = pos < SCREENSHOT_FILE_SIZE ? bmp_byte(pos, fb) : 0u;
    }
    return 1;
}

// ---- run-length coded screenshot -------------------------------------------

enum {
    RLE_HEADER_SIZE = 8u,
    RLE_PIXELS = (uint32_t)LCD_WIDTH * LCD_HEIGHT,
    RLE_MAX_COUNT = 128u,
    RLE_TOKEN_MAX = 1u + 2u * RLE_MAX_COUNT,
};

// Codes the token that starts at pixel *pos into `out` (NULL: size only),
// advances *pos and returns the token length.
static uint16_t rle_token(const uint16_t *fb, uint32_t *pos, uint8_t *out) {
    uint32_t p = *pos;
    uint32_t left = RLE_PIXELS - p;
    uint32_t max = left < RLE_MAX_COUNT ? left : RLE_MAX_COUNT;
    uint32_t n = 1;

    while (n < max && fb[p + n] == fb[p]) {
        ++n;
    }
    if (n >= 2u) {
        if (out) {
            out[0] = (uint8_t)(n - 1u);
            out[1] = (uint8_t)fb[p];
            out[2] = (uint8_t)(fb[p] >> 8);
        }
        *pos = p + n;
        return 3u;
    }
    // Literal pixels up to the next pair of equal neighbours.
    while (n < max && !(p + n + 1u < RLE_PIXELS && fb[p + n] == fb[p + n + 1u])) {
        ++n;
    }
    if (out) {
        out[0] = (uint8_t)(0x7Fu + n);
        for (uint32_t i = 0; i < n; ++i) {
            out[1u + 2u * i] = (uint8_t)fb[p + i];
            out[2u + 2u * i] = (uint8_t)(fb[p + i] >> 8);
        }
    }
    *pos = p + n;
    return (uint16_t)(1u + 2u * n);
}

uint32_t screenshot_rle_size(void) {
    const uint16_t *fb = lcd_framebuffer();
    uint32_t size = RLE_HEADER_SIZE;
    uint32_t pos = 0;

    if (!fb) {
        return 0;
    }
    while (pos < RLE_PIXELS) {
        size += rle_token(fb, &pos, 0);
    }
    return size;
}

// Rendering is sequential (one block transfer); a seek back restarts the coder.
static struct {
    uint32_t start;   // stream offset of `token`
    uint32_t pos;     // next pixel to code
    uint16_t len;
    uint8_t token[RLE_TOKEN_MAX];
} rle;

uint8_t screenshot_rle_render(uint32_t offset, uint8_t *dst, uint16_t len) {
    const uint16_t *fb = lcd_framebuffer();
    static const uint8_t header[RLE_HEADER_SIZE] = {
        'R', '5', '6', '5',
        (uint8_t)LCD_WIDTH, (uint8_t)(LCD_WIDTH >> 8), (uint8_t)LCD_HEIGHT, (uint8_t)(LCD_HEIGHT >> 8),
    };

    if (!dst || !fb) {
        return 0;
    }
    for (uint16_t i = 0; i < len; ++i, ++offset) {
        if (offset < RLE_HEADER_SIZE) {
            dst[i] = header[offset];
            continue;
        }
        if (offset < rle.start || rle.start < RLE_HEADER_SIZE) {
            rle.start = RLE_HEADER_SIZE;
            rle.pos = 0;
            rle.len = 0;
        }
        while (offset >= rle.start + rle.len && rle.pos < RLE_PIXELS) {
            rle.start += rle.len;
            rle.len = rle_token(fb, &rle.pos, rle.token);
        }
        dst[i] = offset < rle.start + rle.len ? rle.token[offset - rle.start] : 0u;
    }
    return 1;
}
