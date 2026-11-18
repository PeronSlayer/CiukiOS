/* fx-q3perf4: the AGP heap clear offers a kernel safe point at least every
 * 64 KiB (ciuki/kzero.h). Trial: a 16 MiB Quake III AGP heap cleared by one
 * memset per run held the display worker for 61 ms.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kzero.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "kzero:%d: %s\n", __LINE__, #c); exit(1); } } while (0)
static unsigned char *base, *last;
static size_t max_gap;
static unsigned points;
void kpreempt_point(void)
{
    /* bytes cleared since the previous safe point: the scan finds the first
     * nonzero byte after the last point (the buffer starts all 0xa5). */
    unsigned char *at = last;
    while (at < base + (16u << 20) && !*at) at++;
    size_t gap = (size_t)(at - last);
    if (gap > max_gap) max_gap = gap;
    last = at; points++;
}
int main(void)
{
    const size_t bytes = 16u << 20; /* the trial's AGP heap: 4096 pages */
    base = malloc(bytes); CHECK(base);
    memset(base, 0xa5, bytes); last = base;
    kzero_preemptible(base, bytes);
    for (size_t i = 0; i < bytes; i++) CHECK(!base[i]);
    CHECK(points == bytes / KZERO_CHUNK && max_gap <= KZERO_CHUNK);
    printf("kzero: 16 MiB AGP heap cleared with %u safe points, at most %zu bytes between two PASS\n", points, max_gap);
    free(base);
    return 0;
}
