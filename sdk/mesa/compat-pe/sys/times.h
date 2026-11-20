/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): Glide3x swlibs/fxmisc/fxos.c fxTime() on the PE target.
 * Its Linux branch reads times(); msvcrt's clock() counts the same process
 * ticks (fxos.c's own WIN32/__DOS__ branch uses clock()). */
#ifndef CIUKI_MESA_SYS_TIMES_H
#define CIUKI_MESA_SYS_TIMES_H
#include <time.h>
struct tms { clock_t tms_utime, tms_stime, tms_cutime, tms_cstime; };
static inline clock_t times(struct tms *t)
{
    clock_t now = clock();
    if (t) { t->tms_utime = now; t->tms_stime = t->tms_cutime = t->tms_cstime = 0; }
    return now;
}
#endif
