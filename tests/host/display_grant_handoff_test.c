/* Production grant admission, with only the scheduler and IRQs adapted.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/cpu.h>
#undef irq_save
#undef irq_restore
static unsigned irq_depth;
#define irq_save() (++irq_depth)
#define irq_restore(f) do { assert((f)==irq_depth); irq_depth--; } while (0)
#include "../../src/kernel/proc/grants.c"

volatile uint64_t g_ticks;
static unsigned sleeps, finish_after, tick_step=1;
static bool conceal;
static char last_record[256];
void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap,fmt);
    int n=vsnprintf(last_record,sizeof(last_record),fmt,ap);
    va_end(ap); assert(n>0 && (size_t)n<sizeof(last_record));
}
void task_sleep_ms(uint32_t ms)
{
    assert(ms==1 && !irq_depth);
    /* The old code refuses before getting here; a later frame must be
     * excluded while the previous frame drains. */
    assert(display_suspended);
    struct process p={.pid=8,.state=PROC_LIVE};
    struct desktop_description d={.kind=DESKTOP_DISPLAY,.owner=8,.maximum=PROT_WRITE,.grant_session=3};
    assert(grant_batch_authorized(&p,&d)==-EBUSY);
    assert(grants_display_suspend(true)==-EBUSY && display_suspended);
    g_ticks+=tick_step;
    if (++sleeps==finish_after) grant_batch_busy(false);
    if (conceal) console_trusted=true;
}
static void fixture(void)
{
    grant_owner=8; presenting=trusted_presenting=0;
    display_suspended=console_trusted=false;
    user_session=active_session=3;
    sleeps=finish_after=0; g_ticks=0; tick_step=1; conceal=false;
}
int main(void)
{
    fixture(); assert(!grants_display_suspend(true) && display_suspended);
    assert(grants_display_suspend(true)==-EBUSY && display_suspended);
    assert(!grants_display_suspend(false) && !display_suspended);
    fixture(); grant_batch_busy(true); finish_after=3;
    assert(!grants_display_suspend(true) && sleeps==3 && !presenting && display_suspended);
    assert(strstr(last_record,"reason=drained") && strstr(last_record,"sleeps=3"));
    assert(!grants_display_suspend(false));
    fixture(); grant_batch_busy(true);
    assert(grants_display_suspend(true)==-EBUSY && sleeps==250 && !display_suspended && presenting==1);
    assert(strstr(last_record,"reason=present-timeout"));
    grant_batch_busy(false); assert(!grants_display_suspend(true));
    fixture(); grant_batch_busy(true); tick_step=0;
    assert(grants_display_suspend(true)==-EBUSY && sleeps==250 && !display_suspended);
    fixture(); grant_batch_busy(true); tick_step=300;
    assert(grants_display_suspend(true)==-EBUSY && sleeps==1 && !display_suspended);
    fixture(); grant_batch_busy(true); finish_after=250;
    assert(!grants_display_suspend(true) && sleeps==250 && display_suspended);
    fixture(); grant_batch_busy(true); conceal=true;
    assert(grants_display_suspend(true)==-EBUSY && sleeps==1 && !display_suspended && console_trusted);
    assert(strstr(last_record,"reason=inactive"));
    fixture(); console_trusted=true;
    assert(grants_display_suspend(true)==-EBUSY && !sleeps && !display_suspended);
    fixture(); active_session++;
    assert(grants_display_suspend(true)==-EBUSY && !sleeps && !display_suspended);
    assert(!irq_depth);
    puts("PASS fx-q3gl43 production grant: admission reserved before drain, competing holder, timeout/frozen clock/oversleep/boundary, concealment and retry");
    return 0;
}
