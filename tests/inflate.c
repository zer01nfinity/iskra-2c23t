#include "../src/inflate.c"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t *buf;
    uint32_t len;
    uint32_t cap;
} sink_t;

static void sink(uint8_t b, void *ctx) {
    sink_t *s = (sink_t *)ctx;
    assert(s->len < s->cap);
    s->buf[s->len++] = b;
}

static uint8_t *read_file(const char *path, uint32_t *len) {
    FILE *f = fopen(path, "rb");
    assert(f);
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)n + 1);
    assert(fread(b, 1, (size_t)n, f) == (size_t)n);
    fclose(f);
    *len = (uint32_t)n;
    return b;
}

// Usage: inflate <compressed> <expected> [...pairs]
int main(int argc, char **argv) {
    assert(argc >= 3 && (argc - 1) % 2 == 0);
    for (int i = 1; i < argc; i += 2) {
        uint32_t clen, elen, out_len = 0;
        uint8_t *c = read_file(argv[i], &clen);
        uint8_t *e = read_file(argv[i + 1], &elen);
        sink_t s = {malloc(elen + 1024), 0, elen + 1024};
        assert(inflate_stream(c, clen, sink, &s, &out_len) == INFLATE_OK);
        assert(out_len == elen && s.len == elen && memcmp(s.buf, e, elen) == 0);
        // truncated input must be rejected, never read out of bounds
        s.len = 0;
        assert(inflate_stream(c, clen / 2, sink, &s, &out_len) != INFLATE_OK);
        free(c);
        free(e);
        free(s.buf);
    }
    printf("inflate: %d streams decoded byte-exact, truncation rejected\n", (argc - 1) / 2);
    return 0;
}
