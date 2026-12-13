/* Fixed lease-page attribution; private, no allocation in syscall hooks.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PAINT_PROFILE_H
#define CIUKI_PAINT_PROFILE_H
#define W32_PAINT_SLOTS 16u
struct w32_paint_slot {
    uint32_t hwnd,tid;
    uint64_t start,blocked_start,word,ipc,vram_read;
    uint32_t wait_op,wait_action;
    uint64_t wait_ms;
};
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
