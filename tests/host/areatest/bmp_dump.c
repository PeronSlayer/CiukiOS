/* fx-areashots: writes the 24-bit BMP of a known 37x23 XRGB8888 panel through the production writer
 * (apps/areatest/shots.c), whole and cropped, so tests/host/test_area_selftest.py can decode the files with the
 * contact sheet's reader and compare every pixel. The pixel (x, y) is blue = 7x + 3y, green = 11x + 5y,
 * red = 13x + y (mod 256), the unused byte 0xee; the pitch is 160 bytes (the panel's rows are padded).
 * usage: bmp_dump <whole.bmp> <crop.bmp> <x> <y> <w> <h>. SPDX-License-Identifier: MIT */
#include "../../../apps/areatest/shots.h"
#include <stdio.h>
#include <stdlib.h>

#define W 37u
#define H 23u
#define PITCH 160u
static int sink(void *context, const void *data, size_t n) { return fwrite(data, 1, n, context) == n ? 0 : -1; }
static int dump(const uint8_t *panel, const char *path, const struct at_shot_rect *r)
{
    FILE *f = fopen(path, "wb");
    if (!f) return 1;
    size_t row = at_bmp_row_bytes(r->w);
    uint8_t *scratch = malloc(row);
    int e = !scratch || at_bmp_write(panel, PITCH, r, scratch, row, sink, f);
    free(scratch);
    return fclose(f) || e;
}
int main(int argc, char **argv)
{
    if (argc != 7) return 2;
    static uint8_t panel[PITCH * H];
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) {
        uint8_t *p = panel + y * PITCH + x * 4;
        p[0] = (uint8_t)(7 * x + 3 * y); p[1] = (uint8_t)(11 * x + 5 * y); p[2] = (uint8_t)(13 * x + y); p[3] = 0xee;
    }
    struct at_shot_request q = {.x = atoi(argv[3]), .y = atoi(argv[4]), .w = atoi(argv[5]), .h = atoi(argv[6])};
    struct at_shot_rect all, crop;
    if (at_shot_crop(&(struct at_shot_request){.full = 1}, W, H, &all) || at_shot_crop(&q, W, H, &crop)) return 3;
    printf("%u %u %u %u\n", crop.x, crop.y, crop.w, crop.h);
    return dump(panel, argv[1], &all) || dump(panel, argv[2], &crop);
}
