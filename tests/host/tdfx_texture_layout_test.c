/* Independent block-size sums against the whole upstream layout port. */
#include <assert.h>
#include <stdio.h>
#include "src/kernel/drivers/video/tdfx/mesa_texture.h"
static unsigned size(unsigned format, unsigned lod, int aspect, unsigned parity)
{
    unsigned w = 1u << lod, h = w;
    if (aspect >= 0) h >>= aspect; else w >>= -aspect;
    if (!w) w = 1;
    if (!h) h = 1;
    unsigned bits = format == 18 ? 32 : format == 10 ? 16 : 8;
    if (format == 17 || format == 22) {
        /* Glide's DXT1 path deliberately uses its FXT1 alignment hack. */
        if (w < 8) w = 8;
        if (h < 4) h = 4;
        bits = 4;
    } else if (format >= 23) {
        if (w < 4) w = 4;
        if (h < 4) h = 4;
        bits = 8;
    } else if (parity != 3) {
        /* Glide's split mip allocations retain at least 2x2 texels,
         * including long thin tails (8x1 occupies 8x2). */
        if (w < 2) w = 2;
        if (h < 2) h = 2;
    }
    return w * h * bits / 8;
}
int main(void)
{
    static const unsigned formats[] = {0, 10, 18, 17, 22, 23, 24, 25, 26};
    unsigned checks = 0;
    for (unsigned f = 0; f < sizeof(formats)/sizeof(*formats); f++)
        for (int aspect = -3; aspect <= 3; aspect++)
            for (unsigned lod = 0; lod <= 11; lod++)
                for (unsigned parity = 1; parity <= 3; parity++) {
                    if (!(parity & (1u << (lod & 1)))) continue;
                    int32_t offset; uint32_t bytes;
                    assert(!tdfx_texture_level(formats[f], lod, aspect, parity, &offset, &bytes));
                    int32_t prefix = 0;
                    if (lod <= 8) {
                        for (unsigned n = lod + 1; n <= 8; n++) if (parity & (1u << (n & 1)))
                            prefix += (int32_t)size(formats[f], n, aspect, 3);
                    } else {
                        for (unsigned n = 9; n <= lod; n++) if (parity & (1u << (n & 1)))
                            prefix -= (int32_t)size(formats[f], n, aspect, 3);
                    }
                    /* Original texBaseAddr stores an aligned 256 anchor. */
                    if (offset != (prefix & ~15)) fprintf(stderr,
                        "format=%u lod=%u aspect=%d parity=%u offset=%d expected=%d\n",
                        formats[f], lod, aspect, parity, offset, prefix & ~15);
                    assert(offset == (prefix & ~15));
                    unsigned expected = (size(formats[f], lod, aspect, parity) + 15u) & ~15u;
                    if (bytes != expected) fprintf(stderr, "format=%u lod=%u aspect=%d parity=%u bytes=%u expected=%u\n",
                        formats[f], lod, aspect, parity, bytes, expected);
                    assert(bytes == expected);
                    checks++;
                }
    puts("tdfx texture original layouts: independent block/aspect/parity/LOD sums PASS");
    printf("%u layout checks\n", checks);
    return 0;
}
