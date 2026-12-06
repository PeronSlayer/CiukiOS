/* SPDX-License-Identifier: GPL-2.0-only
 * fx-hlquit: read() of the display descriptor through the real file syscall
 * dispatcher (src/kernel/proc/syscalls_file.c file_syscall, the first handler
 * of rows 29..51 in core/syscall.c).
 *
 * The contract (docs/design/execution-abi.md, f1-23): "Reading exactly four
 * bytes from the owner's display fd returns its current nonblocking u32
 * mode-change counter." The row is implemented by the desktop descriptor
 * layer (syscalls_desktop.c desktop_fd_syscall); tests/host/proc/
 * desktop_test.c proves that function by calling it directly. Nothing ran
 * the dispatcher in front of it, which answered -EBADF for every descriptor
 * that is not a file: the session desktop's display_poll stopped at its
 * first step on every integrated kernel (trial upd13m, boot 137:
 * "lease-compose-stall ... poll=read poll_error=9").
 *
 * As pointer_dispatch_test.c: the dispatcher's own source, with the
 * descriptor table and the desktop layer bound to internal models of the
 * production answers, so the host compiler can discard the file system. */
#include <assert.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
struct process; struct desktop_description; struct trap_frame; struct proc_object; struct file_description;
#define desktop_fd rd_desktop_fd
#define channel_is_pipe rd_channel_is_pipe
#define desktop_fd_syscall rd_desktop_fd_syscall
#define file_fd_object rd_file_fd_object
#define file_fd rd_file_fd
enum { FD_DISPLAY=7, FD_SURFACE=8, FD_PIPE=9, FD_FREE=10 };
/* Defined before the dispatcher's source (its weak pragmas name two of them):
 * the descriptions are bound in main, once their type is complete. */
static struct desktop_description *rd_display, *rd_surface, *rd_pipe;
static struct proc_object *rd_slot;
static unsigned display_reads, pipe_reads;
static uint32_t rd_nr, rd_fd, rd_bytes, rd_result; static bool rd_called;
/* proc/surface.c desktop_fd: the description behind a desktop descriptor. */
static struct desktop_description *rd_desktop_fd(const struct process *p,int32_t fd)
{
    (void)p;
    return fd==FD_DISPLAY ? rd_display : fd==FD_SURFACE ? rd_surface : fd==FD_PIPE ? rd_pipe : 0;
}
static bool rd_channel_is_pipe(const struct desktop_description *d) { return d && d==rd_pipe; }
/* proc/fdtable.c: every open slot holds an object; none of these is a file. */
static struct proc_object *rd_file_fd_object(const struct process *p,int32_t fd)
{
    (void)p;
    return fd==FD_DISPLAY || fd==FD_SURFACE || fd==FD_PIPE ? rd_slot : 0;
}
static struct file_description *rd_file_fd(const struct process *p,int32_t fd) { (void)p; (void)fd; return 0; }
/* syscalls_desktop.c desktop_fd_syscall, the rows this test reaches: READ of
 * a display is the change counter (four bytes exactly), a pipe's READ is the
 * pipe's. The frame is read through the test's own copy of the call. */
static bool rd_desktop_fd_syscall(struct trap_frame *tf)
{
    (void)tf;
    assert(rd_nr==30u /* CIUKI_SYS_READ */);
    rd_called=true;
    if (rd_fd==FD_PIPE) { pipe_reads++; rd_result=rd_bytes; return true; }
    assert(rd_fd==FD_DISPLAY);
    display_reads++;
    rd_result=rd_bytes==sizeof(uint32_t) ? (uint32_t)sizeof(uint32_t) : (uint32_t)-22 /* EINVAL */;
    return true;
}
#define file_syscall static file_syscall
#include "../../../src/kernel/proc/syscalls_file.c"
#undef file_syscall
static struct process caller;
struct process *proc_current(void) { return &caller; }
static struct desktop_description display={.kind=DESKTOP_DISPLAY}, surface={.kind=DESKTOP_SURFACE},
    pipe_end={.kind=DESKTOP_CHANNEL};
static struct proc_object slot;
static int32_t call(uint32_t nr,int32_t fd,uint32_t bytes)
{
    struct trap_frame tf={.eax=nr,.ebx=(uint32_t)fd,.ecx=0x400000,.edx=bytes};
    rd_nr=nr; rd_fd=(uint32_t)fd; rd_bytes=bytes; rd_called=false;
    assert(file_syscall(&tf));
    if (rd_called) tf.eax=rd_result;
    return (int32_t)tf.eax;
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    assert(CIUKI_SYS_READ==30 && EINVAL==22);
    rd_display=&display; rd_surface=&surface; rd_pipe=&pipe_end; rd_slot=&slot;
    /* The session desktop's display_poll: read(display,&counter,4). */
    assert(call(CIUKI_SYS_READ,FD_DISPLAY,4)==4 && display_reads==1);
    /* Any other length is the display row's own error, not the file layer's. */
    assert(call(CIUKI_SYS_READ,FD_DISPLAY,3)==-EINVAL && display_reads==2);
    puts("PASS fx-hlquit display read: the dispatcher hands read(display) to the desktop descriptor layer (the mode-change counter), any length");
    /* Unchanged: a surface and a free slot are not readable; the display is
     * not writable, has no position and no file status. */
    assert(call(CIUKI_SYS_READ,FD_SURFACE,4)==-EBADF && call(CIUKI_SYS_READ,FD_FREE,4)==-EBADF);
    assert(call(CIUKI_SYS_WRITE,FD_DISPLAY,4)==-EBADF && call(CIUKI_SYS_FSTAT,FD_DISPLAY,0)==-EOPNOTSUPP);
    assert(display_reads==2);
    /* Unchanged (fx-bc-ax): a pipe's read still goes to the channel layer. */
    assert(call(CIUKI_SYS_READ,FD_PIPE,16)==16 && pipe_reads==1 && display_reads==2);
    puts("PASS fx-hlquit display read: surfaces, free slots, WRITE and FSTAT of the display and pipe reads answer as before");
    return 0;
}
