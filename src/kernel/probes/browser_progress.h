/* Private test-controller budget, shared with its host oracle.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_BROWSER_PROGRESS_H
#define CIUKI_BROWSER_PROGRESS_H
#include <stdbool.h>
#include <stdint.h>
struct browser_progress {
    uint32_t bytes[2];
    uint64_t last_ms;
};
static inline bool browser_progress_update(struct browser_progress *p,unsigned phase,
                                           uint32_t bytes,uint64_t now)
{
    if(phase>1 || bytes<=p->bytes[phase] || bytes>256u*1024u*1024u)return false;
    p->bytes[phase]=bytes;p->last_ms=now;return true;
}
static inline uint64_t browser_progress_deadline(const struct browser_progress *p,uint64_t initial)
{
    uint64_t renewed=p->last_ms+120000u;
    return p->last_ms && renewed>initial ? renewed : initial;
}
#endif
