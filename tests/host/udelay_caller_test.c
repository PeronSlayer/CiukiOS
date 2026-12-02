/* Production udelay body, deterministic hardware clock; observe while active.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <ciuki/kernel.h>
#include <ciuki/task.h>
struct task *g_current;
uint64_t g_tsc_per_ms=1000;
bool g_cpu_tsc=true;
static uint64_t ticks;
static bool frozen;
static uint32_t observed;
static uint32_t read_eflags(void) { return 0x200; }
uint64_t ktime_cycles(void)
{
    assert(g_current);
    if (!observed) observed=g_current->delay_caller;
    assert(observed==g_current->delay_caller && observed!=0x12345678);
    return frozen ? 0 : ticks++;
}
#include "udelay_production.inc"
/* Record the actual call instruction's return PC, independent of compiler
 * scheduling of C labels around the call. The tested host is x86-64. */
__attribute__((noinline)) static int call_delay(uint32_t *return_pc)
{
    int result; uintptr_t pc; unsigned us=10;
    __asm__ volatile("call udelay\n1: leaq 1b(%%rip),%1"
        : "=a"(result),"=b"(pc),"+D"(us)
        : : "rcx","rdx","rsi","r8","r9","r10","r11","memory","cc");
    *return_pc=(uint32_t)pc;
    return result;
}
int main(void)
{
    struct task task={.delay_caller=0x12345678};g_current=&task;
    for (unsigned fail=0;fail<2;fail++) {
        frozen=fail;observed=0;ticks=0;
        uint32_t expected=0;
        assert(call_delay(&expected)==(fail ? -EFAULT : 0));
        assert(observed==expected && task.delay_caller==0x12345678);
    }
    puts("udelay active caller: exact return PC, success/broken-clock restoration PASS");
}
