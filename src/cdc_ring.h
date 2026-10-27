#pragma once

// Single-producer / single-consumer byte ring for the USB CDC data path, and
// the bulk-IN packetiser. No hardware access, so it is host-tested
// (tests/cdc_ring.c). The size must be a power of two; one slot stays empty.
//
// The copy loops are out of line (one copy each in usb_msc.o) to save flash.
//
// Concurrency: the producer only writes `head`, the consumer only writes
// `tail`. Resetting (both indices) must not race with either side, so
// callers on the main loop wrap their calls in an interrupt-masked section.

#include <stdint.h>

typedef struct {
    volatile uint8_t *buf;
    uint16_t mask;              // size - 1
    volatile uint16_t head;     // next slot to write
    volatile uint16_t tail;     // next slot to read
} cdc_ring_t;

static inline void cdc_ring_reset(cdc_ring_t *r) {
    r->head = 0;
    r->tail = 0;
}

static inline uint16_t cdc_ring_used(const cdc_ring_t *r) {
    return (uint16_t)((r->head - r->tail) & r->mask);
}

static inline uint16_t cdc_ring_free(const cdc_ring_t *r) {
    return (uint16_t)(r->mask - cdc_ring_used(r));
}

// Copies as much of `src` as fits; returns the number of bytes stored.
__attribute__((noinline, unused)) static uint16_t cdc_ring_put(cdc_ring_t *r, const uint8_t *src, uint16_t len) {
    uint16_t head = r->head;
    uint16_t n = cdc_ring_free(r);
    if (n > len) {
        n = len;
    }
    for (uint16_t i = 0; i < n; ++i) {
        r->buf[head] = src[i];
        head = (uint16_t)((head + 1u) & r->mask);
    }
    r->head = head;
    return n;
}

// Moves up to `max` bytes out; returns the number read.
__attribute__((noinline, unused)) static uint16_t cdc_ring_get(cdc_ring_t *r, uint8_t *dst, uint16_t max) {
    uint16_t tail = r->tail;
    uint16_t n = cdc_ring_used(r);
    if (n > max) {
        n = max;
    }
    for (uint16_t i = 0; i < n; ++i) {
        dst[i] = r->buf[tail];
        tail = (uint16_t)((tail + 1u) & r->mask);
    }
    r->tail = tail;
    return n;
}

// Takes the next bulk-IN packet (up to `packet_size` bytes). Returns 1 when a
// packet must be sent: data, or a zero-length packet that ends a transfer
// whose last packet was full. `*last_full` carries that state between calls.
__attribute__((noinline, unused)) static uint8_t cdc_ring_next_packet(cdc_ring_t *r, uint8_t *packet, uint16_t packet_size,
                                           uint8_t *last_full, uint16_t *len) {
    uint16_t n = cdc_ring_get(r, packet, packet_size);
    *len = n;
    if (!n && !*last_full) {
        return 0;
    }
    *last_full = (uint8_t)(n == packet_size);
    return 1;
}
