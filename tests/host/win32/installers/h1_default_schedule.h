/* Test-only default-action timing shared with the native scheduling test.
 * SPDX-License-Identifier: MIT */
#ifndef H1_DEFAULT_SCHEDULE_H
#define H1_DEFAULT_SCHEDULE_H
#include <stdint.h>
static inline int h1_default_due(uint32_t now, uint32_t start, uint32_t activity,
                                 uint32_t idle, uint32_t after,
                                 uint32_t sent, uint32_t maximum) {
    return sent < maximum && (after ? now - start >= after : now - activity >= idle);
}
#endif
