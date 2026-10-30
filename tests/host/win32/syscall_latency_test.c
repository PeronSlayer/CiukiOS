/* Production diagnostic policy; clock and serial sink only are modeled.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/w32_objects.h>
#include <ciuki/w32_core.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include "../../../src/kernel/proc/win32/latency.h"
static unsigned slow,activity,suppressed;
static char last[512];
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"syscall latency line %u: %s\n",__LINE__,#x); exit(1); } } while (0)
void klog(const char *fmt,...) {
    va_list ap; va_start(ap,fmt); int n=vsnprintf(last,sizeof(last),fmt,ap); va_end(ap);
    CHECK(n>0 && n<=240);
    slow+=strstr(last,"syscall-slow ")!=NULL;
    activity+=strstr(last,"activity ")!=NULL;
    suppressed+=strstr(last,"syscall-suppressed ")!=NULL;
}
#include "syscall_latency_policy.inc"
int main(void) {
    struct task task={.id=56};
    struct process process={.pid=12};
    struct proc_thread thread={.tid=23,.process=&process,.task=&task};
    w32_latency_begin(&task,0);
    w32_latency_record(&task,&thread,0,250,0,W32_FILE,W32_F_READ); CHECK(!slow);
    task.w32_wait_kind=4; task.blocked_ticks=251;
    w32_latency_record(&task,&thread,0,251,0,W32_FILE,W32_F_READ);
    CHECK(slow==1 && strstr(last,"name=ReadFile") && strstr(last,"wait=transport") && strstr(last,"blocked_ms=251"));
    w32_latency_begin(&task,251); CHECK(!task.w32_wait_kind);
    task.user_ticks=800;task.kernel_ticks=10;
    w32_latency_record(&task,&thread,900,1000,251,W32_COUNTER,0);
    CHECK(activity==1 && strstr(last,"user_ms=800 kernel_ms=10 blocked_ms=251"));
    for (unsigned i=0;i<10;i++) w32_latency_record(&task,&thread,1000,1300,251,W32_SERVICE,0);
    CHECK(slow==8 && task.w32_slow_suppressed==3 && task.w32_slow_max==300);
    w32_latency_record(&task,&thread,2000,2001,251,W32_COUNTER,0);
    CHECK(suppressed==1 && !task.w32_slow_suppressed && !task.w32_slow_count);
    CHECK(!strcmp(w32_wait_name(0,1,W32_WORD),"lock"));
    CHECK(!strcmp(w32_wait_name(0,1,W32_SERVICE),"server"));
    CHECK(!strcmp(w32_wait_name(0,1,W32_MESSAGE),"message"));
    CHECK(!strcmp(w32_wait_name(0,0,W32_WAIT),"none"));
    CHECK(!strcmp(w32_call_name(W32_OBJECT,W32_OBJ_CLOSE),"CloseHandle"));
    puts("PASS Win32 syscall latency: 250/251 ms, wait classes, rate limit, suppression, activity CPU split");
    return 0;
}
