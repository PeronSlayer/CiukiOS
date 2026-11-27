/* SPDX-License-Identifier: MIT
 * Private bounded CUR/ANI model, shared by desktop and USER. */
#ifndef CIUKI_CURSORX_H
#define CIUKI_CURSORX_H
#include "iconx.h"
#define CURSORX_FRAMES 32u
#define CURSORX_STEPS 128u
#define CURSORX_EDGE 64u
#define CURSORX_FILE_MAX (1u << 20)
struct cursorx {
    unsigned frames, steps;
    uint32_t offset[CURSORX_FRAMES], bytes[CURSORX_FRAMES];
    uint32_t sequence[CURSORX_STEPS], rate[CURSORX_STEPS];
};
/* Offsets refer to the original iconx source. No heap or file I/O here. */
int cursorx_parse(struct iconx *, struct cursorx *);
int cursorx_decode(struct iconx *, const struct cursorx *, unsigned frame,
                   unsigned size, uint32_t *argb, unsigned *hot_x, unsigned *hot_y);
/* Returns the frame at elapsed time; next receives time to the next step,
 * or zero for a static image. Integer jiffies, without cumulative drift.
 * Inline for the desktop only: its 64-bit division needs the compiler
 * runtime, which the freestanding USER and shell DLLs linking iconx.c lack. */
static inline unsigned cursorx_frame(const struct cursorx *a, uint64_t elapsed, uint64_t *next)
{
    *next=0;
    if (!a->steps || !a->frames) return 0;
    unsigned first=a->sequence[0], distinct=0;
    for (unsigned k=1;k<a->steps;k++) distinct|=a->sequence[k]!=first;
    if (!distinct) return first;
    uint64_t total=0;
    for (unsigned k=0;k<a->steps;k++) total+=a->rate[k];
    if (!total) return 0;
    /* Work in whole-second quotient and remainder to avoid elapsed*60
     * overflow, including very long running desktop sessions. */
    uint64_t ticks=((elapsed/1000000000ull)%total*60 + elapsed%1000000000ull*60/1000000000ull)%total;
    uint64_t end=0;
    for (unsigned k=0;k<a->steps;k++) {
        end+=a->rate[k];
        if (ticks<end) {
            /* Coalesce a run even when it crosses the loop boundary. */
            unsigned frame=a->sequence[k];
            for (unsigned j=(k+1)%a->steps;a->sequence[j]==frame;j=(j+1)%a->steps)
                end+=a->rate[j];
            uint64_t fraction=elapsed%1000000000ull*60%1000000000ull;
            *next=((end-ticks)*1000000000ull-fraction+59)/60;
            return frame;
        }
    }
    return 0;
}
#endif
