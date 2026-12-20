/* Native trap boundary under a register/continuation model.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/task.h>
#define CIUKI_CPU_H
static uint32_t flags;
static unsigned opened,closed,calls;
static uint32_t read_eflags(void) { return flags; }
static void sti(void) { assert(!(flags&0x200u));flags|=0x200u;opened++; }
static void cli(void) { assert(flags&0x200u);flags&=~0x200u;closed++; }
#include "src/kernel/ndis/vxd_provider_kernel.c"
static struct task task;
struct task *g_current=&task;
static struct ndis_user_host host;
static bool live=true,fault,replace,reenter,fail;
static struct ndis_vxd_provider provider={.generation=7};
bool ndis_host_live(const struct ndis_user_host *h) { assert(h==&host);return live; }
int ndis_vxd_provider_call(const struct ndis_vxd_provider *p,uint16_t device,uint16_t service,struct trap_frame *frame)
{
    assert(p==&provider && host.syscall_active && !!(flags&0x200u)==(device==0x97c && service==1));
    calls++;
    if(reenter) assert(!ndis_vxd_provider_native_call(&host,p,device,service,frame));
    if(fault) live=false; /* watchdog would retain the active continuation */
    if(replace) host.generation++;
    frame->eax=0x1234;
    return !fail;
}
int main(void)
{
    task.user=true;task.state=T_RUNNING;task.ndis_user_host=&host;host.generation=7;
    struct trap_frame frame={.eax=42},before=frame;
    reenter=true;
    assert(ndis_vxd_provider_native_call(&host,&provider,0x97c,1,&frame) && frame.eax==0x1234);
    assert(opened==1 && closed==1 && !flags && !host.syscall_active && calls==1);
    assert(ndis_vxd_provider_native_call(&host,&provider,1,3,&frame) && opened==1 && closed==1 && calls==2);
    frame=before;fault=true;
    assert(!ndis_vxd_provider_native_call(&host,&provider,0x97c,1,&frame) && !memcmp(&frame,&before,sizeof(frame)));
    assert(!flags && !host.syscall_active);fault=false;live=true;replace=true;
    assert(!ndis_vxd_provider_native_call(&host,&provider,0x97c,1,&frame) && frame.eax==42);
    replace=false;host.generation=7;fail=true;
    assert(!ndis_vxd_provider_native_call(&host,&provider,0x97c,1,&frame) && frame.eax==42);
    fail=false;
    unsigned n=calls;
    task.ndis_user_host=NULL;assert(!ndis_vxd_provider_native_call(&host,&provider,0x97c,1,&frame));task.ndis_user_host=&host;
    task.user=false;assert(!ndis_vxd_provider_native_call(&host,&provider,0x97c,1,&frame));task.user=true;
    task.state=T_BLOCKED;assert(!ndis_vxd_provider_native_call(&host,&provider,0x97c,1,&frame));task.state=T_RUNNING;
    flags=0x200;assert(!ndis_vxd_provider_native_call(&host,&provider,0x97c,1,&frame));flags=0;
    host.syscall_active=true;assert(!ndis_vxd_provider_native_call(&host,&provider,0x97c,1,&frame));host.syscall_active=false;
    provider.generation=8;assert(!ndis_vxd_provider_native_call(&host,&provider,0x97c,1,&frame));
    assert(calls==n && opened==closed && !host.syscall_active);
    puts("PASS native VxD provider: task ownership, sleeping IF boundary, protected cancellation, generation/result fencing and reentry refusal");
}
