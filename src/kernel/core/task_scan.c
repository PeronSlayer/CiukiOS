/* Retained-reference scanners of the task table (fx-kmod KM10.7,
 * docs/design/kernel-modules.md 10.7). A separate unit so that a host test can
 * run them over a fake task list; task.c itself is unchanged.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/arch.h>
#include <ciuki/mm.h>
#include <ciuki/task.h>
#include <ciuki/sync.h>
#include <ciuki/kmod.h>   /* scanner prototypes (fx-kmod KM10.7) precede their definitions */

extern void task_first_entry(void);
struct task *sched_tasks(void);

/* fx-kmod KM10.7 scanners (docs/design/kernel-modules.md 10.7).
 * A switched-out task's kernel stack holds switch_context's frame (edi, esi,
 * ebx, ebp, return address) at saved_esp (arch/isr.asm switch_context), and
 * a task that has not run yet holds task_first_entry there, over the trap
 * frame prepare_stack copied, whose ebx and esi are the thread's entry and
 * argument (task_create_kernel). The walks never leave the task's own stack. */
/* Kernel addresses are 32 bit: every comparison below is on uint32_t, and a
 * stack word is reached by its offset from the task's own kstack, so the walk
 * never leaves that stack (and a host test with 64-bit pointers can run it). */
static uint32_t stack_low(const struct task *t) { return (uint32_t)(uintptr_t)t->kstack; }
static bool task_scannable(const struct task *t)
{
    if (t->state >= T_ZOMBIE || !t->kstack) return false;
    uint32_t lo = stack_low(t);
    return t->saved_esp >= lo && t->saved_esp - lo <= KSTACK_SIZE - 5 * sizeof(uint32_t) && !(t->saved_esp & 3);
}
static uint32_t stack_word(const struct task *t, uint32_t va)
{
    return *(const uint32_t *)((const uint8_t *)t->kstack + (va - stack_low(t)));
}
unsigned task_references(uint32_t lo, uint32_t hi)
{
    unsigned n = 0;
    uint32_t f = irq_save();
    for (const struct task *t = sched_tasks(); t; t = t->all_next) {
        bool in = ksync_addr_in((uintptr_t)t, lo, hi) || ksync_addr_in((uintptr_t)t->kstack, lo, hi);
        if (!in && t != g_current && task_scannable(t) &&
            stack_word(t, t->saved_esp + 4 * sizeof(uint32_t)) == (uint32_t)(uintptr_t)task_first_entry) {
            uint32_t frame = t->saved_esp + 5 * sizeof(uint32_t);
            uint32_t ebx_at = frame + __builtin_offsetof(struct trap_frame, ebx);
            uint32_t esi_at = frame + __builtin_offsetof(struct trap_frame, esi);
            if (esi_at - stack_low(t) <= KSTACK_SIZE - sizeof(uint32_t))
                in = ksync_addr_in(stack_word(t, ebx_at), lo, hi) || ksync_addr_in(stack_word(t, esi_at), lo, hi);
        }
        n += in;
    }
    irq_restore(f);
    return n;
}
/* Every task but the caller: the saved return address and the EBP chain in
 * its kernel stack (the walk of hangdiag.c dump, `-fno-omit-frame-pointer`). */
unsigned task_stack_references(uint32_t lo, uint32_t hi)
{
    unsigned n = 0;
    uint32_t f = irq_save();
    for (const struct task *t = sched_tasks(); t; t = t->all_next) {
        if (t == g_current || !task_scannable(t)) continue;
        uint32_t slo = stack_low(t), shi = slo + KSTACK_SIZE;
        n += ksync_addr_in(stack_word(t, t->saved_esp + 4 * sizeof(uint32_t)), lo, hi);
        uint32_t ebp = stack_word(t, t->saved_esp + 3 * sizeof(uint32_t));
        for (unsigned i = 0; i < 64; i++) {
            if (ebp < slo || ebp > shi - 8 || (ebp & 3)) break;
            uint32_t next = stack_word(t, ebp), ret = stack_word(t, ebp + 4);
            n += ksync_addr_in(ret, lo, hi);
            if (next <= ebp) break;
            ebp = next;
        }
    }
    irq_restore(f);
    return n;
}
