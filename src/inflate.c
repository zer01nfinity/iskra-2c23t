#include "inflate.h"

// Canonical-Huffman DEFLATE decoder in the style of "tinf" (J. Ibsen), reduced
// to a streaming, window-limited form for the FPGA bitstream.

typedef struct {
    uint16_t counts[16];    // number of codes of each length
    uint16_t symbols[288];  // symbols ordered by code
} inf_tree_t;

typedef struct {
    const uint8_t *src;
    const uint8_t *end;
    uint32_t bitbuf;
    uint8_t bitcount;
    uint8_t overrun;
    inflate_emit_fn_t emit;
    void *ctx;
    uint32_t out_len;
    uint16_t wpos;
    uint8_t window[INFLATE_WINDOW];
    inf_tree_t ltree;
    inf_tree_t dtree;
} inf_state_t;

static const uint16_t length_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258,
};
static const uint8_t length_bits[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0,
};
static const uint16_t dist_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577,
};
static const uint8_t dist_bits[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13,
};
static const uint8_t clcidx[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

static uint32_t getbits(inf_state_t *s, uint8_t n) {
    uint32_t v;
    while (s->bitcount < n) {
        uint32_t byte = 0;
        if (s->src < s->end) {
            byte = *s->src++;
        } else {
            s->overrun = 1;
        }
        s->bitbuf |= byte << s->bitcount;
        s->bitcount = (uint8_t)(s->bitcount + 8u);
    }
    v = n ? (s->bitbuf & ((1u << n) - 1u)) : 0u;
    s->bitbuf >>= n;
    s->bitcount = (uint8_t)(s->bitcount - n);
    return v;
}

static int build_tree(inf_tree_t *t, const uint8_t *lengths, uint16_t num) {
    uint16_t offs[16];
    uint32_t available = 1;
    uint32_t used = 0;

    for (uint8_t i = 0; i < 16u; ++i) {
        t->counts[i] = 0;
    }
    for (uint16_t i = 0; i < num; ++i) {
        t->counts[lengths[i]]++;
    }
    t->counts[0] = 0;
    {
        uint16_t sum = 0;
        for (uint8_t i = 0; i < 16u; ++i) {
            offs[i] = sum;
            sum = (uint16_t)(sum + t->counts[i]);
        }
    }
    // Reject over-subscribed code sets (incomplete sets are allowed, as in zlib).
    for (uint8_t i = 1; i < 16u; ++i) {
        available <<= 1;
        used = t->counts[i];
        if (used > available) {
            return INFLATE_DATA_ERROR;
        }
        available -= used;
    }
    for (uint16_t i = 0; i < num; ++i) {
        if (lengths[i]) {
            t->symbols[offs[lengths[i]]++] = i;
        }
    }
    return INFLATE_OK;
}

static int decode_symbol(inf_state_t *s, const inf_tree_t *t) {
    int32_t sum = 0;
    int32_t cur = 0;
    for (uint8_t len = 1; len < 16u; ++len) {
        cur = 2 * cur + (int32_t)getbits(s, 1);
        sum += t->counts[len];
        cur -= t->counts[len];
        if (cur < 0) {
            return t->symbols[sum + cur];
        }
        if (s->overrun) {
            break;
        }
    }
    return INFLATE_DATA_ERROR;
}

static void put_byte(inf_state_t *s, uint8_t b) {
    s->window[s->wpos] = b;
    s->wpos = (uint16_t)((s->wpos + 1u) & (INFLATE_WINDOW - 1u));
    s->out_len++;
    s->emit(b, s->ctx);
}

static void build_fixed_trees(inf_state_t *s) {
    uint8_t lengths[288];
    uint16_t i;
    for (i = 0; i < 144u; ++i) lengths[i] = 8;
    for (; i < 256u; ++i) lengths[i] = 9;
    for (; i < 280u; ++i) lengths[i] = 7;
    for (; i < 288u; ++i) lengths[i] = 8;
    (void)build_tree(&s->ltree, lengths, 288);
    for (i = 0; i < 30u; ++i) lengths[i] = 5;
    (void)build_tree(&s->dtree, lengths, 30);
}

static int decode_dynamic_trees(inf_state_t *s) {
    uint8_t lengths[288 + 32];
    inf_tree_t *code_tree = &s->dtree;   // reused as the code-length tree
    uint16_t hlit = (uint16_t)(getbits(s, 5) + 257u);
    uint16_t hdist = (uint16_t)(getbits(s, 5) + 1u);
    uint8_t hclen = (uint8_t)(getbits(s, 4) + 4u);
    uint16_t num = 0;

    if (hlit > 286u || hdist > 30u) {
        return INFLATE_DATA_ERROR;
    }
    for (uint8_t i = 0; i < 19u; ++i) {
        lengths[clcidx[i]] = i < hclen ? (uint8_t)getbits(s, 3) : 0u;
    }
    if (build_tree(code_tree, lengths, 19) != INFLATE_OK) {
        return INFLATE_DATA_ERROR;
    }
    while (num < hlit + hdist) {
        int sym = decode_symbol(s, code_tree);
        uint8_t prev;
        uint8_t rep;
        if (sym < 0) {
            return INFLATE_DATA_ERROR;
        }
        if (sym < 16) {
            lengths[num++] = (uint8_t)sym;
            continue;
        }
        if (sym == 16) {
            if (!num) {
                return INFLATE_DATA_ERROR;
            }
            prev = lengths[num - 1u];
            rep = (uint8_t)(getbits(s, 2) + 3u);
        } else if (sym == 17) {
            prev = 0;
            rep = (uint8_t)(getbits(s, 3) + 3u);
        } else {
            prev = 0;
            rep = (uint8_t)(getbits(s, 7) + 11u);
        }
        if (num + rep > hlit + hdist) {
            return INFLATE_DATA_ERROR;
        }
        while (rep--) {
            lengths[num++] = prev;
        }
    }
    if (!lengths[256]) {
        return INFLATE_DATA_ERROR;
    }
    if (build_tree(&s->ltree, lengths, hlit) != INFLATE_OK ||
        build_tree(&s->dtree, lengths + hlit, hdist) != INFLATE_OK) {
        return INFLATE_DATA_ERROR;
    }
    return INFLATE_OK;
}

static int inflate_block_data(inf_state_t *s) {
    for (;;) {
        int sym = decode_symbol(s, &s->ltree);
        if (sym < 0 || s->overrun) {
            return INFLATE_DATA_ERROR;
        }
        if (sym < 256) {
            put_byte(s, (uint8_t)sym);
            continue;
        }
        if (sym == 256) {
            return INFLATE_OK;
        }
        sym -= 257;
        if (sym >= 29) {
            return INFLATE_DATA_ERROR;
        }
        uint16_t len = (uint16_t)(length_base[sym] + getbits(s, length_bits[sym]));
        int dsym = decode_symbol(s, &s->dtree);
        if (dsym < 0 || dsym >= 30) {
            return INFLATE_DATA_ERROR;
        }
        uint32_t dist = dist_base[dsym] + getbits(s, dist_bits[dsym]);
        if (dist > INFLATE_WINDOW || dist > s->out_len) {
            return INFLATE_DATA_ERROR;
        }
        uint16_t from = (uint16_t)((s->wpos + INFLATE_WINDOW - dist) & (INFLATE_WINDOW - 1u));
        while (len--) {
            uint8_t b = s->window[from];
            from = (uint16_t)((from + 1u) & (INFLATE_WINDOW - 1u));
            put_byte(s, b);
        }
    }
}

static int inflate_stored(inf_state_t *s) {
    uint16_t len;
    uint16_t nlen;
    // discard remaining bits in the current byte
    s->bitbuf = 0;
    s->bitcount = 0;
    if (s->end - s->src < 4) {
        return INFLATE_DATA_ERROR;
    }
    len = (uint16_t)(s->src[0] | (s->src[1] << 8));
    nlen = (uint16_t)(s->src[2] | (s->src[3] << 8));
    s->src += 4;
    if (len != (uint16_t)~nlen || s->end - s->src < len) {
        return INFLATE_DATA_ERROR;
    }
    while (len--) {
        put_byte(s, *s->src++);
    }
    return INFLATE_OK;
}

int inflate_stream(const uint8_t *src, uint32_t src_len, inflate_emit_fn_t emit, void *ctx, uint32_t *out_len) {
    inf_state_t s;
    uint32_t final;

    s.src = src;
    s.end = src + src_len;
    s.bitbuf = 0;
    s.bitcount = 0;
    s.overrun = 0;
    s.emit = emit;
    s.ctx = ctx;
    s.out_len = 0;
    s.wpos = 0;

    do {
        uint32_t type;
        int res;
        final = getbits(&s, 1);
        type = getbits(&s, 2);
        if (type == 0u) {
            res = inflate_stored(&s);
        } else if (type == 1u) {
            build_fixed_trees(&s);
            res = inflate_block_data(&s);
        } else if (type == 2u) {
            res = decode_dynamic_trees(&s);
            if (res == INFLATE_OK) {
                res = inflate_block_data(&s);
            }
        } else {
            res = INFLATE_DATA_ERROR;
        }
        if (res != INFLATE_OK || s.overrun) {
            return INFLATE_DATA_ERROR;
        }
    } while (!final);

    if (out_len) {
        *out_len = s.out_len;
    }
    return INFLATE_OK;
}
