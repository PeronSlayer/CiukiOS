/* Production native pipe syscalls on the process/desktop RAM fixture.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_DESKTOP_HOST_MAIN pipe_desktop_fixture_main
#include "desktop_test.c"
static int pipe_syscall(unsigned op,int fd,uint32_t buffer,unsigned bytes)
{
    struct trap_frame f={.eax=op,.ebx=(uint32_t)fd,.ecx=buffer,.edx=bytes};
    CHECK(desktop_fd_syscall(&f));return (int32_t)f.eax;
}
static void native_pipes(void)
{
    struct process *p;struct proc_thread *t=make_process(proc_supervisor(),&p);desktop_select(t);
    unsigned heap=heap_blocks,pages=pages_used;uint8_t data[4096],back[4096];
    for(unsigned i=0;i<sizeof(data);i++)data[i]=(uint8_t)(i*37+i/256);
    CHECK(!ua_write(p->memory,BUFFER,data,sizeof(data)));
    struct trap_frame create={.eax=CIUKI_SYS_CHANNEL_PAIR,.ebx=BUFFER,.ecx=CIUKI_CHANNEL_PIPE};
    CHECK(!desktop_syscall(&create));int32_t fds[2];CHECK(!ua_read(p->memory,fds,BUFFER,sizeof(fds)));
    struct desktop_description *r=desktop_fd(p,fds[0]),*w=desktop_fd(p,fds[1]);
    CHECK(channel_is_pipe(r)&&channel_is_pipe(w));
    CHECK(!desktop_fcntl(p,fds[0],F_GETFD,0)&&!desktop_fcntl(p,fds[1],F_GETFD,0));
    CHECK(desktop_fcntl(p,fds[0],F_GETFL,0)==O_RDONLY&&desktop_fcntl(p,fds[1],F_GETFL,0)==O_WRONLY);
    CHECK(!desktop_fcntl(p,fds[0],F_SETFL,O_NONBLOCK)&&!desktop_fcntl(p,fds[1],F_SETFL,O_NONBLOCK));
    CHECK(!channel_poll_events(r)&&(channel_poll_events(w)&POLLOUT));
    CHECK(pipe_syscall(CIUKI_SYS_READ,fds[0],BUFFER,1)==-EAGAIN);
    CHECK(!desktop_fcntl(p,fds[0],F_SETFL,0));on_schedule=desktop_interrupt_wait;
    CHECK(pipe_syscall(CIUKI_SYS_READ,fds[0],BUFFER,1)==-EINTR);
    t->interrupted=false;CHECK(!t->operation&&!t->cleanup);
    CHECK(!desktop_fcntl(p,fds[0],F_SETFL,O_NONBLOCK));
    CHECK(pipe_syscall(CIUKI_SYS_WRITE,fds[0],BUFFER,1)==-EBADF);
    CHECK(pipe_syscall(CIUKI_SYS_READ,fds[1],BUFFER,1)==-EBADF);
    CHECK(!pipe_syscall(CIUKI_SYS_READ,fds[0],0,0));
    CHECK(!ua_write(p->memory,BUFFER,data,sizeof(data)));
    CHECK(pipe_syscall(CIUKI_SYS_WRITE,fds[1],BUFFER,4096)==4096);
    CHECK((channel_poll_events(r)&POLLIN)&&!(channel_poll_events(w)&POLLOUT));
    CHECK(pipe_syscall(CIUKI_SYS_WRITE,fds[1],BUFFER,1)==-EAGAIN);
    CHECK(pipe_syscall(CIUKI_SYS_READ,fds[0],0,1)==-EFAULT);
    CHECK(pipe_syscall(CIUKI_SYS_READ,fds[0],BUFFER,37)==37);
    CHECK(!ua_read(p->memory,back,BUFFER,37)&&!memcmp(back,data,37));
    CHECK(pipe_syscall(CIUKI_SYS_WRITE,fds[1],BUFFER,38)==-EAGAIN); /* atomic short write */
    CHECK(pipe_syscall(CIUKI_SYS_WRITE,fds[1],BUFFER,37)==37);
    CHECK(pipe_syscall(CIUKI_SYS_READ,fds[0],BUFFER,4096)==4096);
    CHECK(!ua_read(p->memory,back,BUFFER,sizeof(back)));
    CHECK(!memcmp(back,data+37,4096-37)&&!memcmp(back+4096-37,data,37));
    CHECK(channel_send(p,fds[1],BUFFER,0)==-EBADF&&channel_recv(p,fds[0],BUFFER,0)==-EBADF);
    CHECK(pipe_syscall(CIUKI_SYS_LSEEK64,fds[0],0,0)==-ESPIPE);
    CHECK(pipe_syscall(CIUKI_SYS_FSTAT,fds[0],BUFFER,0)==0);
    struct ciuki_stat st;CHECK(!ua_read(p->memory,&st,BUFFER,sizeof(st))&&(st.st_mode&0170000)==0010000&&st.st_blksize==4096);
    int dup=desktop_dup(p,fds[1],0,false,0);CHECK(dup>=0);CHECK(!desktop_close(p,fds[1]));
    CHECK(pipe_syscall(CIUKI_SYS_READ,fds[0],BUFFER,1)==-EAGAIN);
    CHECK(!desktop_close(p,dup));CHECK((channel_poll_events(r)&POLLHUP));
    CHECK(!pipe_syscall(CIUKI_SYS_READ,fds[0],BUFFER,1));CHECK(!desktop_close(p,fds[0]));
    CHECK(heap_blocks==heap&&pages_used==pages);
    CHECK(!channel_pipe_pair(p,fds));
    struct process *child;CHECK(!proc_prepare(p,&child));
    const struct ciuki_spawn_fd maps[]={{-1,0},{fds[1],1},{fds[1],2}};
    CHECK(!proc_inherit(child,p,maps,3));
    CHECK(child->fds[1].object==p->fds[fds[1]].object&&child->fds[2].object==child->fds[1].object);
    CHECK(!desktop_fcntl(p,fds[0],F_SETFL,O_NONBLOCK));
    CHECK(!desktop_close(p,fds[1]));
    CHECK(pipe_syscall(CIUKI_SYS_READ,fds[0],BUFFER,1)==-EAGAIN);
    proc_discard(child);
    CHECK(!pipe_syscall(CIUKI_SYS_READ,fds[0],BUFFER,1));CHECK(!desktop_close(p,fds[0]));
    CHECK(heap_blocks==heap&&pages_used==pages);
    for(int fail=0;fail<8;fail++) {
        alloc_fail=fail;int e=channel_pipe_pair(p,fds);alloc_fail=-1;
        if(!e){CHECK(!desktop_close(p,fds[0]));CHECK(!desktop_close(p,fds[1]));}
        else CHECK(e==-ENOMEM);CHECK(heap_blocks==heap&&pages_used==pages);
    }
    CHECK(!channel_pipe_pair(p,fds));w=desktop_fd(p,fds[1]);
    CHECK(!desktop_close(p,fds[0]));CHECK(channel_poll_events(w)&POLLERR);
    unsigned signals=pipe_calls;CHECK(pipe_syscall(CIUKI_SYS_WRITE,fds[1],BUFFER,1)==-EPIPE);
    CHECK(pipe_calls==signals+1&&(t->pending&CIUKI_SIGBIT(SIGPIPE)));CHECK(!desktop_close(p,fds[1]));
    desktop_clean(p);puts("PASS native pipes: real syscalls, byte order/wrap, atomic writes, poll, EOF/EPIPE, dup, faults and reclamation");
}
int main(void)
{
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);controller.state=T_RUNNING;g_current=&controller;proc_init();
    native_pipes();CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);free(ram);return 0;
}
