/* XF-1: decode .BMP files through the production framing and DIB parser and
 * dump top-down RGB triples for a Pillow cross-check.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../../sdk/win32/user32/bmpfile.h"
int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    FILE *f = fopen(argv[1], "rb"); if (!f) return 2;
    static uint8_t buf[1 << 20]; uint32_t n = (uint32_t)fread(buf, 1, sizeof(buf), f); fclose(f);
    uint32_t dn, off, at, rle; struct dib_layout d;
    if (!bmp_file_frame(buf, n, &dn, &off)) { puts("REJECT frame"); return 1; }
    const uint8_t *dib = buf + BMP_FILE_HEADER;
    if (!bmp_dib_admit(dib, dn, off, &d, &at, &rle)) { puts("REJECT dib"); return 1; }
    uint8_t *px = 0; const uint8_t *bits = dib + at;
    if (rle) {
        px = calloc(1, d.size);
        if (!dib_rle(&d, bits, rle, px)) { puts("REJECT rle"); return 1; }
        bits = px;
    } else if (!dib_pixels_valid(&d, bits, dn - at)) { puts("REJECT pixels"); return 1; }
    printf("%u %u\n", d.width, d.height);
    for (uint32_t y = 0; y < d.height; y++) {
        uint32_t row = d.top_down ? y : d.height - 1 - y;
        for (uint32_t x = 0; x < d.width; x++) {
            uint32_t c = dib_rgb(dib, &d, bits + row * d.pitch, x);
            printf("%u,%u,%u%c", c >> 16 & 255, c >> 8 & 255, c & 255, x + 1 == d.width ? '\n' : ' ');
        }
    }
    free(px);
    return 0;
}
