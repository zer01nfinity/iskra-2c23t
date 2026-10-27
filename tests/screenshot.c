// Run-length coded screenshot (SCREENSHOT:RLE?): decode and compare.
#include <stdint.h>
static uint16_t fake_fb[320 * 240];
#include "../src/display.h"
const uint16_t *lcd_framebuffer(void) { return fake_fb; }
#include "../src/screenshot.c"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 320, H = 240, N = W * H };

static uint8_t stream[1 + 3 * N];

static uint32_t encode(uint16_t chunk) {
    uint32_t size = screenshot_rle_size();
    assert(size <= sizeof(stream));
    for (uint32_t off = 0; off < size; off += chunk) {
        uint16_t n = (uint16_t)(size - off < chunk ? size - off : chunk);
        assert(screenshot_rle_render(off, stream + off, n));
    }
    return size;
}

static void decode_and_check(uint32_t size) {
    static uint16_t out[N];
    uint32_t p = 8, px = 0;
    assert(!memcmp(stream, "R565", 4));
    assert((stream[4] | stream[5] << 8) == W && (stream[6] | stream[7] << 8) == H);
    while (p < size) {
        uint8_t h = stream[p++];
        if (h < 0x80u) {
            uint16_t v = (uint16_t)(stream[p] | stream[p + 1] << 8);
            p += 2;
            for (uint32_t i = 0; i <= h; ++i) out[px++] = v;
        } else {
            for (uint32_t i = 0; i < h - 0x7Fu; ++i, p += 2) out[px++] = (uint16_t)(stream[p] | stream[p + 1] << 8);
        }
        assert(px <= N);
    }
    assert(p == size && px == N);
    assert(!memcmp(out, fake_fb, sizeof(out)));
}

int main(void) {
    // flat screen: 600 runs of 128 pixels
    for (uint32_t i = 0; i < N; ++i) fake_fb[i] = 0x1234;
    uint32_t size = encode(256);
    assert(size == 8u + 3u * (N / 128u));
    decode_and_check(size);

    // UI-like: bands, text-like noise, a lone pixel at the very end
    srand(7);
    for (uint32_t i = 0; i < N; ++i) {
        uint32_t y = i / W;
        fake_fb[i] = (uint16_t)(y < 20 ? 0x0841 : (y % 37 < 3 ? (uint16_t)rand() : 0x2104));
    }
    fake_fb[N - 1] = 0xFFFF;
    for (uint16_t chunk = 1; chunk <= 4096; chunk = (uint16_t)(chunk * 5u + 3u)) {
        size = encode(chunk);
        decode_and_check(size);
    }
    // worst case (no two equal neighbours) stays within 1 + 1/128 of raw
    for (uint32_t i = 0; i < N; ++i) fake_fb[i] = (uint16_t)i;
    size = encode(512);
    assert(size <= 8u + 2u * N + N / 128u + 1u);
    decode_and_check(size);
    // seek back restarts the coder
    uint8_t a[32], b[32];
    screenshot_rle_render(1000, a, 32);
    screenshot_rle_render(10, b, 32);
    screenshot_rle_render(1000, b, 32);
    assert(!memcmp(a, b, 32));
    printf("screenshot rle: ok\n");
    return 0;
}
