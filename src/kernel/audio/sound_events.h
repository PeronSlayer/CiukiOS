/* Fixed storage, caller supplies serialization. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_SOUND_EVENTS_H
#define CIUKI_SOUND_EVENTS_H
#include <ciuki/abi.h>
#define SOUND_EVENTS 16u
#define SOUND_RECENT 32u
struct sound_events {
    struct ciuki_sound_event pending[SOUND_EVENTS];
    struct { uint32_t pid, window, flags; uint64_t at; int valid; } recent[SOUND_RECENT];
    unsigned head, count, next;
};
static inline int sound_event_push(struct sound_events *q, struct ciuki_sound_event e, uint64_t now)
{
    if (!e.pid || !e.kind) return 0;
    for (unsigned i=0; i<q->count; i++) {
        struct ciuki_sound_event *p=&q->pending[(q->head+i)%SOUND_EVENTS];
        if (p->pid==e.pid && p->window==e.window && p->flags==e.flags) {
            p->kind|=e.kind;
            if (p->count!=UINT32_MAX) p->count++;
            return 0;
        }
    }
    for (unsigned i=0; i<SOUND_RECENT; i++)
        if (q->recent[i].valid && q->recent[i].pid==e.pid && q->recent[i].window==e.window &&
            q->recent[i].flags==e.flags && now-q->recent[i].at<250) return 0;
    unsigned r=q->next++%SOUND_RECENT;
    q->recent[r].pid=e.pid; q->recent[r].window=e.window; q->recent[r].flags=e.flags;
    q->recent[r].at=now; q->recent[r].valid=1;
    if (q->count==SOUND_EVENTS) { q->head=(q->head+1)%SOUND_EVENTS; q->count--; }
    e.version=1; e.size=sizeof(e); e.count=1; e.reserved=0;
    q->pending[(q->head+q->count++)%SOUND_EVENTS]=e;
    return 1;
}
static inline struct ciuki_sound_event sound_event_pop(struct sound_events *q)
{
    struct ciuki_sound_event e={.version=1,.size=sizeof(e)};
    if (q->count) { e=q->pending[q->head]; q->head=(q->head+1)%SOUND_EVENTS; q->count--; }
    return e;
}
#endif
