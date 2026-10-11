#include "fpga_bitstream.h"
#include "inflate.h"

uint8_t fpga_bitstream_stream(fpga_bitstream_emit_fn_t emit, void *ctx) {
    uint32_t produced = 0;
    if (inflate_stream(fpga_bitstream_z, fpga_bitstream_z_len, emit, ctx, &produced) != INFLATE_OK) {
        return 0;
    }
    return produced == fpga_bitstream_len;
}
