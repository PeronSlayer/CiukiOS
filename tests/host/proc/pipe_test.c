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
/* fx-instexit: ends of an anonymous pipe travel as channel-message
 * attachments to a peer of the same credential, the way the DOS agent of a
 * Win32 caller (DESK_DOS_RUN with STARTF_USESTDHANDLES) and the Terminal
 * (DESK_DOS_PIPE) hand a DOS program's standard handles to the desktop.
 * acc-installers 59d52159: the send was refused with EBADF and the agent
 * ended with 255 before the desktop saw the request. */
static void pipe_attachments(void)
{
    struct process *p,*q;struct proc_thread *t=make_process(proc_supervisor(),&p),*tq=make_process(proc_supervisor(),&q);
    desktop_select(t);
    unsigned base_heap=heap_blocks,base_pages=pages_used;
    int32_t link[2],fds[2];CHECK(!channel_connect(p,q,link));
    unsigned heap=heap_blocks,pages=pages_used;
    CHECK(!channel_pipe_pair(p,fds));
    CHECK(!ua_write(p->memory,BUFFER+1024,"ciuki\r\n",7));CHECK(pipe_syscall(CIUKI_SYS_WRITE,fds[1],BUFFER+1024,7)==7);
    struct desktop_description *r=desktop_fd(p,fds[0]),*w=desktop_fd(p,fds[1]);
    struct channel *pipe=r->u.endpoint.channel;
    /* Standard input, output and error (output twice, as a Win32 parent that
     * gives hStdOutput and hStdError the same handle). */
    struct ciuki_message m={.length=1,.data={'r'},.fd_count=3,.fds={fds[0],fds[1],fds[1]}},got;
    desktop_message(p,&m);CHECK(!channel_send(p,link[0],BUFFER,0));
    /* The creator closes its own descriptors while the request is queued (a
     * Win32 parent after CreateProcess, the Terminal after DOS_PIPE): the
     * queued ends hold both sides, nothing is revoked. */
    CHECK(!desktop_close(p,fds[0])&&!desktop_close(p,fds[1]));
    CHECK(!pipe->revoked[0]&&!pipe->revoked[1]&&pipe->open[0]&&pipe->open[1]);
    desktop_select(tq);
    CHECK(channel_recv(q,link[1],BUFFER,0)==1);CHECK(!ua_read(q->memory,&got,BUFFER,sizeof(got)));
    CHECK(got.fd_count==3&&got.sender_pid==p->pid&&got.length==1&&got.data[0]=='r');
    /* The same ends with the same access, close-on-exec like a surface. */
    CHECK(desktop_fd(q,got.fds[0])==r&&desktop_fd(q,got.fds[1])==w&&desktop_fd(q,got.fds[2])==w);
    for(unsigned i=0;i<3;i++)CHECK(q->fds[got.fds[i]].flags==FD_CLOEXEC);
    CHECK(pipe_syscall(CIUKI_SYS_WRITE,got.fds[0],BUFFER+1024,1)==-EBADF);
    CHECK(pipe_syscall(CIUKI_SYS_READ,got.fds[1],BUFFER+1024,1)==-EBADF);
    /* What the DOS VM requires of its creator's descriptors 0 and 1 (CREATE with CIUKI_DOSVM_BOOT_STDIO). */
    CHECK(channel_pipe_end(desktop_fd(q,got.fds[0]),false,q)&&channel_pipe_end(desktop_fd(q,got.fds[1]),true,q));
    /* The desktop passes them on to /Programs/dosbox as 0, 1 and 5 (DESK_DOS_PIPE_FD). A close-on-exec
     * descriptor is no source of an explicit spawn mapping (proc_fd_validate), so the receiver clears
     * the flag first (apps/desktop/launch_fds.h); the child then holds the same ends and may use them. */
    { struct process *child;CHECK(!proc_prepare(q,&child));
      const struct ciuki_spawn_fd maps[]={{got.fds[0],0},{got.fds[1],1},{got.fds[2],5}};
      CHECK(proc_inherit(child,q,maps,3)==-EBADF&&!child->fds[0].object&&!child->fds[1].object&&!child->fds[5].object);
      for(unsigned i=0;i<3;i++)CHECK(!desktop_fcntl(q,got.fds[i],F_SETFD,0));
      CHECK(!proc_inherit(child,q,maps,3));
      CHECK(child->fds[0].object==&r->object&&child->fds[1].object==&w->object&&child->fds[5].object==&w->object);
      CHECK(channel_pipe_end(desktop_fd(child,0),false,child)&&channel_pipe_end(desktop_fd(child,1),true,child));
      proc_discard(child); }
    char text[8];
    CHECK(pipe_syscall(CIUKI_SYS_READ,got.fds[0],BUFFER+1024,32)==7);
    CHECK(!ua_read(q->memory,text,BUFFER+1024,7)&&!memcmp(text,"ciuki\r\n",7));
    CHECK(!ua_write(q->memory,BUFFER+1024,"got:",4));CHECK(pipe_syscall(CIUKI_SYS_WRITE,got.fds[1],BUFFER+1024,4)==4);
    CHECK(!desktop_close(q,got.fds[1]));CHECK(pipe->open[1]);          /* standard error still holds the write end */
    CHECK(!desktop_close(q,got.fds[2]));CHECK(!pipe->open[1]);
    CHECK(pipe_syscall(CIUKI_SYS_READ,got.fds[0],BUFFER+1024,32)==4);
    CHECK(!pipe_syscall(CIUKI_SYS_READ,got.fds[0],BUFFER+1024,32));    /* end of file: every writer is gone */
    CHECK(!desktop_close(q,got.fds[0]));
    CHECK(heap_blocks==heap&&pages_used==pages);
    /* A queued end that is never received is released with its message. */
    desktop_select(t);CHECK(!channel_pipe_pair(p,fds));
    r=desktop_fd(p,fds[0]);uint32_t refs=r->references;
    m=(struct ciuki_message){.fd_count=1,.fds={fds[0]}};desktop_message(p,&m);CHECK(!channel_send(p,link[0],BUFFER,0));
    CHECK(r->references==refs+1);
    /* Refusals leave no reference behind: a message endpoint and a stale number
     * are no attachment (EBADF, as before); an end the sender may no longer
     * use (EACCES); a receiving endpoint of another credential (EPERM). */
    m.fds[0]=link[0];desktop_message(p,&m);CHECK(channel_send(p,link[0],BUFFER,0)==-EBADF);
    m.fds[0]=CIUKI_OPEN_MAX-1;desktop_message(p,&m);CHECK(channel_send(p,link[0],BUFFER,0)==-EBADF);
    m.fds[0]=fds[1];w=desktop_fd(p,fds[1]);refs=w->references;
    w->u.endpoint.channel->revoked[1]=true;desktop_message(p,&m);CHECK(channel_send(p,link[0],BUFFER,0)==-EACCES);
    w->u.endpoint.channel->revoked[1]=false;
    uint32_t uid=q->subject->credential.uid;q->subject->credential.uid=uid+1;
    desktop_message(p,&m);CHECK(channel_send(p,link[0],BUFFER,0)==-EPERM);
    q->subject->credential.uid=uid;
    CHECK(w->references==refs&&desktop_objects.messages==1);
    CHECK(!desktop_close(p,fds[0])&&!desktop_close(p,fds[1]));
    CHECK(!desktop_close(q,link[1]));CHECK(!desktop_objects.messages);   /* the unreceived request and its end */
    CHECK(!desktop_close(p,link[0]));
    CHECK(heap_blocks==base_heap&&pages_used==base_pages);
    stop_collect(q);desktop_select(t);desktop_clean(p);
    puts("PASS pipe attachments: both ends to a same-credential peer, same access, close-on-exec, explicit inheritance after the flag is cleared, creator close in transit, EOF, refusals and reclamation");
}
int main(void)
{
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);controller.state=T_RUNNING;g_current=&controller;proc_init();
    native_pipes();CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);
    pipe_attachments();CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);free(ram);return 0;
}
