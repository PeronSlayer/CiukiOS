/* SPDX-License-Identifier: MIT -- absolute deadline to native poll timeout. */
#ifndef CIUKI_UI_WAIT_TIME_H
#define CIUKI_UI_WAIT_TIME_H
#include <limits.h>
#include <stdint.h>
static inline int du_wait_ms(uint64_t now,uint64_t deadline)
{
    if (deadline==UINT64_MAX) return -1;
    if (deadline<=now) return 0;
    uint64_t ns=deadline-now, ms=ns/1000000u+(ns%1000000u!=0);
    return ms>INT_MAX ? INT_MAX : (int)ms;
}
#endif
