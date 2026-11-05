/* SPDX-License-Identifier: GPL-2.0-only
 * Real DEVCTL syscall routing. Internal linkage/high inlining lets the host
 * compiler discard unrelated file syscalls; no filesystem is mocked here. */
#include <assert.h>
#include <stdio.h>
#define file_syscall static file_syscall
#include "../../../src/kernel/proc/syscalls_file.c"
#undef file_syscall
static struct process caller;
struct process *proc_current(void) { return &caller; }
static unsigned admitted;
int grant_input_devctl(struct process *p,int32_t fd,uint32_t command,uint32_t address,uint32_t bytes)
{
    assert(p==&caller && fd==17 && address==0x400000 && bytes==16);
    assert(command==INPUT_POINTER_GET || command==INPUT_POINTER_SET);
    admitted++; return -EBUSY;
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    struct trap_frame tf={.eax=CIUKI_SYS_DEVCTL,.ebx=17,.ecx=INPUT_POINTER_GET,.edx=0x400000,.esi=16};
    assert(file_syscall(&tf) && (int32_t)tf.eax==-EBUSY && admitted==1);
    tf=(struct trap_frame){.eax=CIUKI_SYS_DEVCTL,.ebx=17,.ecx=INPUT_POINTER_SET,.edx=0x400000,.esi=16};
    assert(file_syscall(&tf) && (int32_t)tf.eax==-EBUSY && admitted==2);
    tf=(struct trap_frame){.eax=CIUKI_SYS_DEVCTL,.ecx=INPUT_POINTER_GET,.edi=1};
    assert(file_syscall(&tf) && (int32_t)tf.eax==-EINVAL && admitted==2);
    tf=(struct trap_frame){.eax=CIUKI_SYS_DEVCTL,.ecx=INPUT_POINTER_SET,.ebp=1};
    assert(file_syscall(&tf) && (int32_t)tf.eax==-EINVAL && admitted==2);
    puts("pointer syscall dispatch: GET/SET routed to active-grant boundary; reserved flags refused PASS");
    return 0;
}
