/* Private observation state for the authored AREAIDLE guest. No scheduling
 * or policy changes; snapshots come from the production VM. GPL-2.0-only. */
#ifndef CIUKI_DOSVM_AREA_H
#define CIUKI_DOSVM_AREA_H
#include <stdint.h>
#include <stdbool.h>
struct dosvm_area {
    uint64_t last_tick;
    uint32_t background_ticks, idle_base, idle_delta;
    bool active, polling;
};
static inline void dosvm_area_begin(struct dosvm_area *a,uint64_t tick)
{ *a=(struct dosvm_area){.last_tick=tick,.active=true}; }
static inline void dosvm_area_tick(struct dosvm_area *a,uint64_t tick,bool focused,bool paused)
{
    if(a->active && !a->polling && !focused && !paused && tick-a->last_tick>=500) {
        if(a->background_ticks<2)a->background_ticks++;
        a->last_tick=tick;
    }
}
static inline void dosvm_area_poll(struct dosvm_area *a,uint32_t idle)
{ if(a->active && !a->polling) {a->idle_base=idle;a->polling=true;} }
static inline bool dosvm_area_finish(struct dosvm_area *a,uint32_t idle)
{
    a->idle_delta=idle-a->idle_base;
    bool pass=a->active && a->polling && a->background_ticks>=2 && a->idle_delta>0;
    a->active=false;
    return pass;
}
#endif
