/* Region coverage oracle and allocation-failure transactions.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct xddx instance;
static unsigned live, allocations, refuse;
static void *allocate(void *ctx, unsigned long bytes)
{ (void)ctx; if (++allocations == refuse) return NULL; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *p, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(p && live); live--; free(p); }
static const struct xddx_services sv = {.alloc = allocate, .free = release};
static unsigned random_state = 42;
static unsigned next(void) { return random_state = random_state * 1664525u + 1013904223u; }
static int inside(RegionPtr r, int x, int y)
{
    for (int i = 0; i < REGION_NUM_RECTS(r); i++) {
        BoxPtr b = REGION_RECTS(r) + i;
        if (x >= b->x1 && x < b->x2 && y >= b->y1 && y < b->y2) return 1;
    }
    return 0;
}
static void canonical(RegionPtr r)
{
    int n = REGION_NUM_RECTS(r);
    BoxPtr b = REGION_RECTS(r);
    for (int i = 0; i < n; i++) {
        assert(b[i].x1 < b[i].x2 && b[i].y1 < b[i].y2);
        assert(b[i].x1 >= r->extents.x1 && b[i].x2 <= r->extents.x2);
        assert(b[i].y1 >= r->extents.y1 && b[i].y2 <= r->extents.y2);
        if (i) assert(b[i-1].y2 <= b[i].y1 ||
            (b[i-1].y1 == b[i].y1 && b[i-1].y2 == b[i].y2 && b[i-1].x2 < b[i].x1));
    }
}
static void random_region(RegionPtr r)
{
    REGION_NULL(NULL, r);
    for (int i = 0; i < 6; i++) {
        int x = (next() >> 16) % 24, y = (next() >> 16) % 24;
        BoxRec box = {x, y, x + 1 + (next() >> 16) % 8, y + 1 + (next() >> 16) % 8};
        RegionRec one; REGION_INIT(NULL, &one, &box, 1);
        assert(REGION_UNION(NULL, r, r, &one));
    }
    canonical(r);
}
int main(void)
{
    instance.sv = &sv; xddx_current = &instance;
    unsigned long comparisons = 0;
    for (int trial = 0; trial < 250; trial++) {
        RegionRec a, b, result, copy;
        random_region(&a); random_region(&b); REGION_NULL(NULL, &result); REGION_NULL(NULL, &copy);
        assert(REGION_COPY(NULL, &copy, &a) && REGION_EQUAL(NULL, &copy, &a));
        assert(!a.data || !a.data->numRects || a.data != copy.data);
        for (int op = 0; op < 3; op++) {
            Bool ok = op == 0 ? REGION_INTERSECT(NULL, &result, &a, &b) :
                op == 1 ? REGION_UNION(NULL, &result, &a, &b) : REGION_SUBTRACT(NULL, &result, &a, &b);
            assert(ok); canonical(&result);
            for (int y = -1; y < 33; y++) for (int x = -1; x < 33; x++) {
                int av = inside(&a, x, y), bv = inside(&b, x, y);
                assert(inside(&result, x, y) == (op == 0 ? av && bv : op == 1 ? av || bv : av && !bv));
                comparisons++;
            }
            RegionRec alias; REGION_NULL(NULL, &alias); assert(REGION_COPY(NULL, &alias, &a));
            assert(op == 0 ? REGION_INTERSECT(NULL, &alias, &alias, &b) :
                op == 1 ? REGION_UNION(NULL, &alias, &alias, &b) : REGION_SUBTRACT(NULL, &alias, &alias, &b));
            assert(REGION_EQUAL(NULL, &alias, &result)); REGION_UNINIT(NULL, &alias);
            REGION_NULL(NULL, &alias); assert(REGION_COPY(NULL, &alias, &b));
            assert(op == 0 ? REGION_INTERSECT(NULL, &alias, &a, &alias) :
                op == 1 ? REGION_UNION(NULL, &alias, &a, &alias) : REGION_SUBTRACT(NULL, &alias, &a, &alias));
            assert(REGION_EQUAL(NULL, &alias, &result)); REGION_UNINIT(NULL, &alias);
            /* Each fallible allocation must preserve the previous destination. */
            unsigned begin = allocations;
            assert(op == 0 ? REGION_INTERSECT(NULL, &result, &a, &b) :
                op == 1 ? REGION_UNION(NULL, &result, &a, &b) : REGION_SUBTRACT(NULL, &result, &a, &b));
            unsigned count = allocations - begin;
            for (unsigned fail = 1; fail <= count; fail++) {
                RegionRec old; REGION_NULL(NULL, &old); assert(REGION_COPY(NULL, &old, &result));
                unsigned held = live; refuse = allocations + fail;
                Bool accepted = op == 0 ? REGION_INTERSECT(NULL, &result, &a, &b) :
                    op == 1 ? REGION_UNION(NULL, &result, &a, &b) : REGION_SUBTRACT(NULL, &result, &a, &b);
                refuse = 0;
                /* pixman may refuse a shrink yet retain a valid successful result. */
                if (!accepted) assert(instance.fault && REGION_EQUAL(NULL, &result, &old) && live == held);
                else assert(REGION_EQUAL(NULL, &result, &old));
                instance.fault = NULL; REGION_UNINIT(NULL, &old);
            }
        }
        REGION_TRANSLATE(NULL, &copy, 2, -3);
        for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++)
            assert(inside(&copy, x + 2, y - 3) == inside(&a, x, y));
        REGION_EMPTY(NULL, &a); assert(!REGION_NUM_RECTS(&a));
        REGION_UNINIT(NULL, &a); REGION_UNINIT(NULL, &a); REGION_UNINIT(NULL, &b);
        REGION_UNINIT(NULL, &result); REGION_UNINIT(NULL, &copy); assert(!live);
    }
    RegionRec r; BoxRec edge = {32760, -32768, 32767, -32760};
    REGION_INIT(NULL, &r, &edge, 1); REGION_TRANSLATE(NULL, &r, 4, -4);
    assert(r.extents.x1 == 32764 && r.extents.x2 == 32767 && r.extents.y1 == -32768 && r.extents.y2 == -32764);
    REGION_TRANSLATE(NULL, &r, INT_MAX, INT_MIN); assert(!REGION_NUM_RECTS(&r));
    REGION_UNINIT(NULL, &r); assert(!live && !instance.fault);
    printf("PASS regions: %lu raster comparisons, canonical bands, alias/deep copy, OOM and 16-bit clipping\n", comparisons);
}
