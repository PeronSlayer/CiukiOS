/* Fixed lease-page attribution; private, no allocation in syscall hooks.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PAINT_PROFILE_H
#define CIUKI_PAINT_PROFILE_H
#include <ciuki/task.h>
#define W32_PAINT_SLOTS CIUKI_W32_PAINT_SLOTS
#define W32_PAINT_WAITS 8u
/* Private observation batch: one wake endpoint for all dependencies. */
struct w32_wait_observation {
    uint32_t object,type,owner,value;
};
struct proc_thread;
void w32_paint_wait_batch(struct proc_thread *,uint32_t,const struct w32_wait_observation *,
        unsigned,uint64_t,uint64_t,uint64_t,uint64_t) __attribute__((weak));
struct w32_paint_wait_detail {
    uint32_t op,object,type,owner,value,count;
    uint64_t blocked,wall,max_wall;
};
#define W32_PAINT_SLOW_MS CIUKI_W32_PAINT_SLOW_MS
#define W32_PAINT_TOP CIUKI_W32_PAINT_TOP
struct w32_paint_sample {
    struct ciuki_w32_paint_call call;
    uint32_t wall_us,user_us,faults;
    uint64_t read,written;
};
struct w32_paint_calls {
    struct w32_paint_sample top[W32_PAINT_TOP];
    struct {uint32_t count,faults;uint64_t us;} totals[CIUKI_W32_GDI_SURFACE+1];
    uint32_t count,dropped,sequence,faults_start;
    uint64_t start,ticks_start,user_start,read_start,written_start;
};
struct w32_paint_slot {
    uint32_t hwnd,tid;
    uint64_t start,blocked_start,word,ipc,vram_read;
    uint64_t user_start,kernel_start,fault_start,fault_blocked_start;
    uint32_t faults_start;
    uint32_t wait_op,wait_action;
    uint64_t wait_ms;
    struct w32_paint_wait_detail waits[W32_PAINT_WAITS];
    uint32_t wait_dropped;
    uint64_t vram_written,device_copy,peer_read,peer_written;
    struct task_fault_classes classes;
    struct w32_paint_calls calls;
};
/* A presenter can finish several roots in one turn. Keep value copies
 * separate from live HWND slots so re-exposure cannot overwrite them. */
#define W32_PAINT_REPORTS 4u
struct w32_paint_report {
    struct w32_paint_slot slot;
    struct ciuki_w32_paint page;
    uint64_t end,user,kernel,blocked,fault,fault_blocked;
    uint32_t publisher,faults,fault_open,wait,object,peer,dependency,dropped;
};
/* WORD's value is an expected word, not necessarily a thread id. Only
 * typed mutex/thread waits supply OWNER. Keep unknown ownership explicit. */
static inline void w32_paint_wait_charge(struct w32_paint_slot *p,uint32_t op,uint32_t object,
        uint32_t type,uint32_t owner,uint32_t value,uint64_t wall,uint64_t blocked) {
    unsigned i=0;
    for (;i<W32_PAINT_WAITS;i++) {
        struct w32_paint_wait_detail *w=&p->waits[i];
        if (!w->count || (w->op==op && w->object==object && w->type==type && w->owner==owner && w->value==value)) break;
    }
    if (i==W32_PAINT_WAITS) {p->wait_dropped++;return;}
    struct w32_paint_wait_detail *w=&p->waits[i];
    w->op=op;w->object=object;w->type=type;w->owner=owner;w->value=value;w->count++;
    w->blocked+=blocked;w->wall+=wall;if (wall>w->max_wall) w->max_wall=wall;
}
static inline struct w32_paint_slot *w32_paint_find(struct w32_paint_slot *slots,uint32_t hwnd) {
    for (unsigned i=0;i<W32_PAINT_SLOTS;i++) if (slots[i].hwnd==hwnd) return &slots[i];
    return 0;
}
static inline void w32_paint_charge(struct w32_paint_slot *slots,uint32_t tid,uint32_t op,uint32_t action,uint64_t ms,uint64_t blocked_end) {
    for (unsigned i=0;i<W32_PAINT_SLOTS;i++) if (slots[i].hwnd && slots[i].tid==tid) {
        /* BEGIN can snapshot an already open wait. Intersect this completed
         * syscall's blocked interval with each page's cumulative snapshot. */
        uint64_t overlap=blocked_end>slots[i].blocked_start ? blocked_end-slots[i].blocked_start : 0;
        uint64_t charged=ms<overlap ? ms : overlap;
        if (charged>slots[i].wait_ms) {slots[i].wait_ms=charged;slots[i].wait_op=op;slots[i].wait_action=action;}
        if (op==W32_WORD) slots[i].word+=charged;
        if (op==0x80000000u && (action==CIUKI_SYS_CHANNEL_RECV || action==CIUKI_SYS_CHANNEL_SEND)) slots[i].ipc+=charged;
    }
}
#endif
