/* XF-2: decode an ICO or a raw RT_ICON image through the production iconx
 * core (BI_BITFIELDS, V4/V5 headers, PNG) and dump straight ARGB.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../../apps/libdeskui/iconx.h"
#include "../../../../apps/libdeskui/iconpng.h"
#include "../../../../apps/libdeskui/iconpng.inc"
int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    FILE *f = fopen(argv[1], "rb"); if (!f) return 2;
    static uint8_t buf[1 << 20]; uint32_t n = (uint32_t)fread(buf, 1, sizeof(buf), f); fclose(f);
    unsigned size = (unsigned)atoi(argv[2]);
    static struct iconx x; static uint32_t px[ICONX_SIZE_MAX * ICONX_SIZE_MAX];
    struct iconx_memory m = {buf, n};
    iconx_init(&x, iconx_memory_read, &m, n); x.png = du_iconx_png;
    int e = n >= 4 && !buf[0] && !buf[1] && buf[2] == 1 && !buf[3] ? iconx_extract(&x, 0, size, px)
                                                                   : iconx_decode(&x, 0, n, size, px);
    if (e) { printf("REJECT %d\n", e); return 1; }
    printf("OK %u\n", size);
    for (unsigned i = 0; i < size * size; i++) printf("%08x%c", px[i], (i + 1) % size ? ' ' : '\n');
    return 0;
}
