/* SPDX-License-Identifier: GPL-2.0-only
 * Real DEVCTL syscall routing. Internal linkage/high inlining lets the host
 * compiler discard unrelated file syscalls; no filesystem is mocked here. */
#include <assert.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
/* fx-bc-ax: file_syscall first offers pipe descriptors to the desktop
 * channel layer through weak hooks, which the compiler cannot fold. Bind
 * them to internal models of the production answer for a caller without a
 * descriptor table: desktop_fd() is NULL when p->fds is NULL
 * (proc/surface.c) and channel_is_pipe(NULL) is false (proc/channel.c). */
struct process; struct desktop_description; struct trap_frame;
#define desktop_fd pd_desktop_fd
#define channel_is_pipe pd_channel_is_pipe
#define desktop_fd_syscall pd_desktop_fd_syscall
static struct desktop_description *pd_desktop_fd(const struct process *p,int32_t fd) { (void)p; (void)fd; return 0; }
static bool pd_channel_is_pipe(const struct desktop_description *d) { return d!=0; }
static bool pd_desktop_fd_syscall(struct trap_frame *tf) { (void)tf; assert(!"no pipe descriptor exists"); return false; }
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
