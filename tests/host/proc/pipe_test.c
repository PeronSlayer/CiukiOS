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
/* fx-instexit round 3 (design review P2-1): a send that waits for queue
 * space has retained its attached pipe ends and not yet queued them. Another
 * thread of the sender closes the sender's descriptors of both ends in that
 * window (schedule callback). The ends stay the send's until it queues them
 * (the receiver then gets ends it can use: before round 3 they were revoked
 * and answered EACCES) or until it is given up (the close then takes effect:
 * an end the sender holds through nothing else is revoked and released, one
 * it still holds through a duplicate is untouched). A third variant ends the
 * sender itself while its send waits: that send delivers nothing, so it keeps
 * nothing. */
static struct process *wait_sender,*wait_receiver;static struct proc_thread *wait_receiver_thread;
static struct channel *wait_pipe;static int32_t wait_fds[2],wait_link;static unsigned wait_mode;
enum { WAIT_QUEUED,WAIT_INTERRUPTED,WAIT_SENDER_ENDS };
static void close_during_send(void)
{
    on_schedule=0;
    if(wait_mode==WAIT_SENDER_ENDS) {
        /* The process is ended while its thread waits; the ends are its own. */
        proc_stop(wait_sender,37,0);
        CHECK(wait_pipe->revoked[0]&&wait_pipe->revoked[1]);
        return;
    }
    CHECK(!desktop_close(wait_sender,wait_fds[0])&&!desktop_close(wait_sender,wait_fds[1]));
    /* The waiting send holds both sides. */
    CHECK(!wait_pipe->revoked[0]&&!wait_pipe->revoked[1]&&wait_pipe->open[0]&&wait_pipe->open[1]);
    if(wait_mode==WAIT_QUEUED) {
        /* The receiver takes one message: room for the waiting one. */
        struct task *sender=g_current;desktop_select(wait_receiver_thread);
        CHECK(channel_recv(wait_receiver,wait_link,BUFFER,0)==1);
        g_current=sender;
    } else proc_thread_for(g_current)->interrupted=true;
}
static void pipe_attachment_waits(void)
{
    for(unsigned mode=WAIT_QUEUED;mode<=WAIT_SENDER_ENDS;mode++) {
        struct process *p,*q;struct proc_thread *t=make_process(proc_supervisor(),&p),*tq=make_process(proc_supervisor(),&q);
        desktop_select(t);
        int32_t link[2],fds[2];CHECK(!channel_connect(p,q,link));
        unsigned heap=heap_blocks,pages=pages_used;
        CHECK(!channel_pipe_pair(p,fds));
        CHECK(!ua_write(p->memory,BUFFER+1024,"ciuki\r\n",7));CHECK(pipe_syscall(CIUKI_SYS_WRITE,fds[1],BUFFER+1024,7)==7);
        struct desktop_description *r=desktop_fd(p,fds[0]),*w=desktop_fd(p,fds[1]);
        struct channel *pipe=r->u.endpoint.channel;
        struct ciuki_message m={.length=1,.data={'f'}},got;desktop_message(p,&m);
        for(unsigned i=0;i<CIUKI_CHANNEL_QUEUE_MAX;i++)CHECK(!channel_send(p,link[0],BUFFER,0));
        m=(struct ciuki_message){.length=1,.data={'r'},.fd_count=3,.fds={fds[0],fds[1],fds[1]}};desktop_message(p,&m);
        /* A send that does not wait holds nothing afterwards. */
        CHECK(channel_send(p,link[0],BUFFER,DONTWAIT)==-EAGAIN&&r->references==1&&w->references==1);
        int keep=-1;
        if(mode==WAIT_INTERRUPTED) {
            /* The sender keeps a duplicate of the write end, and one operation
             * of a third thread is still inside the read end (the reference
             * channel_begin takes), so both sides can be observed afterwards. */
            keep=desktop_dup(p,fds[1],0,false,0);CHECK(keep>=0);r->object.retain(&r->object);
        }
        wait_sender=p;wait_receiver=q;wait_receiver_thread=tq;wait_pipe=pipe;wait_fds[0]=fds[0];wait_fds[1]=fds[1];
        wait_link=link[1];wait_mode=mode;on_schedule=close_during_send;
        int sent=channel_send(p,link[0],BUFFER,0);
        CHECK(!on_schedule&&!t->operation&&!t->cleanup);
        if(mode==WAIT_QUEUED) {
            CHECK(!sent&&!desktop_fd(p,fds[0])&&!desktop_fd(p,fds[1]));          /* no descriptor of the pipe is left in the sender */
            CHECK(!pipe->revoked[0]&&!pipe->revoked[1]&&pipe->open[0]&&pipe->open[1]&&r->references==1&&w->references==2);
            desktop_select(tq);
            for(unsigned i=1;i<CIUKI_CHANNEL_QUEUE_MAX;i++)CHECK(channel_recv(q,link[1],BUFFER,0)==1);
            CHECK(channel_recv(q,link[1],BUFFER,0)==1);CHECK(!ua_read(q->memory,&got,BUFFER,sizeof(got)));
            CHECK(got.fd_count==3&&got.data[0]=='r'&&desktop_fd(q,got.fds[0])==r&&desktop_fd(q,got.fds[1])==w&&desktop_fd(q,got.fds[2])==w);
            CHECK(channel_pipe_end(desktop_fd(q,got.fds[0]),false,q)&&channel_pipe_end(desktop_fd(q,got.fds[1]),true,q));
            char text[8];
            CHECK(pipe_syscall(CIUKI_SYS_READ,got.fds[0],BUFFER+1024,32)==7);     /* EACCES before round 3 */
            CHECK(!ua_read(q->memory,text,BUFFER+1024,7)&&!memcmp(text,"ciuki\r\n",7));
            CHECK(!ua_write(q->memory,BUFFER+1024,"got:",4));CHECK(pipe_syscall(CIUKI_SYS_WRITE,got.fds[1],BUFFER+1024,4)==4);
            CHECK(!desktop_close(q,got.fds[1])&&!desktop_close(q,got.fds[2]));
            CHECK(pipe_syscall(CIUKI_SYS_READ,got.fds[0],BUFFER+1024,32)==4&&!pipe_syscall(CIUKI_SYS_READ,got.fds[0],BUFFER+1024,32));
            CHECK(!desktop_close(q,got.fds[0]));
        } else if(mode==WAIT_INTERRUPTED) {
            CHECK(sent==-EINTR);t->interrupted=false;
            CHECK(!desktop_fd(p,fds[0])&&!desktop_fd(p,fds[1])&&desktop_fd(p,keep)==w);
            /* The read end: no descriptor and no send any more, so the close
             * took effect; the third thread's operation sees it revoked. */
            CHECK(pipe->revoked[0]&&pipe->open[0]&&r->references==1);
            uint8_t byte;CHECK(channel_pipe_kernel_rw(r,&byte,1,false,0,0)==-EACCES);
            r->object.release(&r->object);CHECK(!pipe->open[0]);
            /* The write end: the duplicate still holds it. */
            CHECK(!pipe->revoked[1]&&pipe->open[1]&&w->references==1);
            unsigned signals=pipe_calls;CHECK(pipe_syscall(CIUKI_SYS_WRITE,keep,BUFFER+1024,1)==-EPIPE&&pipe_calls==signals+1);
            t->pending&=~CIUKI_SIGBIT(SIGPIPE);
            CHECK(!desktop_close(p,keep));
            desktop_select(tq);
            for(unsigned i=0;i<CIUKI_CHANNEL_QUEUE_MAX;i++)CHECK(channel_recv(q,link[1],BUFFER,0)==1);
            CHECK(channel_recv(q,link[1],BUFFER,DONTWAIT)==-EAGAIN);              /* the message with the ends was never queued */
        } else {
            CHECK(sent==-EACCES&&p->state==PROC_STOPPING);
            CHECK(pipe->revoked[0]&&pipe->revoked[1]);
            g_current=&controller;task_kill(t->task,37);proc_collect();          /* the trap boundary ends the thread; collection closes the ends */
            desktop_select(tq);
            for(unsigned i=0;i<CIUKI_CHANNEL_QUEUE_MAX;i++)CHECK(channel_recv(q,link[1],BUFFER,0)==1);
            CHECK(!channel_recv(q,link[1],BUFFER,0));                             /* end of the link: no message with the ends */
            CHECK(!desktop_close(q,link[1]));
            stop_collect(q);
            struct desktop_ledger l;desktop_snapshot(&l);CHECK(!l.descriptions&&!l.pages&&!l.channels&&!l.messages);
            continue;
        }
        CHECK(heap_blocks==heap&&pages_used==pages);
        CHECK(!desktop_close(q,link[1]));desktop_select(t);CHECK(!desktop_close(p,link[0]));
        stop_collect(q);desktop_select(t);desktop_clean(p);
    }
    puts("PASS pipe attachment waits: a send waiting for queue space holds its ends against the sender's close until it queues them (usable by the receiver) or is given up (the close takes effect, a duplicate keeps its side); an ending sender's waiting send holds nothing");
}
/* fx-instexit round 3 (design review P2-2): a pipe lives while a process
 * holds a handle to it. Microsoft Learn, "Anonymous Pipe Operations": "An
 * anonymous pipe exists until all pipe handles, both read and write, have
 * been closed"; "Handle Inheritance": "A duplicated or inherited handle is a
 * unique value, but it refers to the same object as the original handle". The
 * end of the process that created the pipe closes that process's handles
 * only: ends another live process of the same credential holds (inherited,
 * received as an attachment, or still queued for it) stay usable. Revocation
 * at the creator's end is kept for every side nobody of that credential
 * holds. */
static struct proc_thread *spawn_inheriting(struct process *parent,const struct ciuki_spawn_fd *maps,unsigned count,struct process **out)
{
    struct ciuki_file file=fixture_file();struct proc_strings *s=proc_strings_new();
    CHECK(s&&proc_strings_add(s,"child",6,false)==0);
    CHECK(proc_spawn_file(parent,&file,s,maps,count,0,0,out)>0);proc_strings_free(s);
    for(unsigned i=0;i<CIUKI_THREAD_MAX;i++){struct proc_thread *t=proc_thread_slot(i);if(t&&t->process==*out)return t;}
    CHECK(false);return 0;
}
/* The holder reads what the creator wrote, writes, reads that back, and sees
 * the end of file once the last write handle is closed. */
static void pipe_used(struct process *holder,int32_t in,int32_t out,int32_t out2)
{
    char text[8];
    CHECK(channel_pipe_end(desktop_fd(holder,in),false,holder)&&channel_pipe_end(desktop_fd(holder,out),true,holder));
    CHECK(pipe_syscall(CIUKI_SYS_READ,in,BUFFER+1024,32)==7);
    CHECK(!ua_read(holder->memory,text,BUFFER+1024,7)&&!memcmp(text,"ciuki\r\n",7));
    CHECK(!ua_write(holder->memory,BUFFER+1024,"got:",4));CHECK(pipe_syscall(CIUKI_SYS_WRITE,out,BUFFER+1024,4)==4);
    CHECK(pipe_syscall(CIUKI_SYS_READ,in,BUFFER+1024,32)==4);
    CHECK(!ua_read(holder->memory,text,BUFFER+1024,4)&&!memcmp(text,"got:",4));
    CHECK(!desktop_close(holder,out));if(out2>=0)CHECK(!desktop_close(holder,out2));
    CHECK(!pipe_syscall(CIUKI_SYS_READ,in,BUFFER+1024,32));CHECK(!desktop_close(holder,in));
}
static struct channel *new_pipe(struct process *p,int32_t fds[2],struct desktop_description **r,struct desktop_description **w)
{
    CHECK(!channel_pipe_pair(p,fds));
    CHECK(!ua_write(p->memory,BUFFER+1024,"ciuki\r\n",7));CHECK(pipe_syscall(CIUKI_SYS_WRITE,fds[1],BUFFER+1024,7)==7);
    *r=desktop_fd(p,fds[0]);*w=desktop_fd(p,fds[1]);
    return (*r)->u.endpoint.channel;
}
static void pipe_creator_exit(void)
{
    struct desktop_ledger l;
    struct desktop_description *r,*w;int32_t fds[2],link[2];struct ciuki_message m,got;
    /* 1. Inherited standard handles (a Win32 parent that starts a child with
     *    redirected handles and ends): the child, then its own child after it. */
    { struct process *p,*c,*g;struct proc_thread *t=make_process(proc_supervisor(),&p);desktop_select(t);
      struct channel *pipe=new_pipe(p,fds,&r,&w);
      const struct ciuki_spawn_fd maps[]={{fds[0],0},{fds[1],1},{fds[1],2}};
      struct proc_thread *tc=spawn_inheriting(p,maps,3,&c);
      CHECK(desktop_fd(c,0)==r&&desktop_fd(c,1)==w&&desktop_fd(c,2)==w);
      stop_collect(p);
      CHECK(!pipe->revoked[0]&&!pipe->revoked[1]&&pipe->open[0]&&pipe->open[1]&&r->references==1&&w->references==2);
      struct proc_thread *tg=spawn_inheriting(c,0,0,&g);                 /* descriptors 0, 1 and 2 pass on as standard handles do */
      CHECK(desktop_fd(g,0)==r&&desktop_fd(g,1)==w&&desktop_fd(g,2)==w);
      stop_collect(c);(void)tc;
      CHECK(!pipe->revoked[0]&&!pipe->revoked[1]&&pipe->open[0]&&pipe->open[1]&&r->references==1&&w->references==2);
      desktop_select(tg);pipe_used(g,0,1,2);
      stop_collect(g);desktop_snapshot(&l);CHECK(!l.descriptions&&!l.pages&&!l.channels&&!l.messages); }
    /* 2. Received as attachments and passed on (the DOS agent of a Win32
     *    caller, the session desktop, the DOS Box): the requester ends while
     *    the program it started still runs. */
    { struct process *p,*q,*box;struct proc_thread *t=make_process(proc_supervisor(),&p),*tq=make_process(proc_supervisor(),&q);
      desktop_select(t);CHECK(!channel_connect(p,q,link));
      struct channel *pipe=new_pipe(p,fds,&r,&w);
      m=(struct ciuki_message){.length=1,.data={'r'},.fd_count=3,.fds={fds[0],fds[1],fds[1]}};
      desktop_message(p,&m);CHECK(!channel_send(p,link[0],BUFFER,0));
      desktop_select(tq);CHECK(channel_recv(q,link[1],BUFFER,0)==1);CHECK(!ua_read(q->memory,&got,BUFFER,sizeof(got)));
      for(unsigned i=0;i<3;i++)CHECK(!desktop_fcntl(q,got.fds[i],F_SETFD,0));
      /* As the desktop starts the DOS Box: 0, 1 and DESK_DOS_PIPE_FD; its own descriptor 2 is not passed. */
      const struct ciuki_spawn_fd maps[]={{got.fds[0],0},{got.fds[1],1},{-1,2},{got.fds[2],5}};
      struct proc_thread *tb=spawn_inheriting(q,maps,4,&box);
      CHECK(desktop_fd(box,0)==r&&desktop_fd(box,1)==w&&!desktop_fd(box,2)&&desktop_fd(box,5)==w);
      for(unsigned i=0;i<3;i++)CHECK(!desktop_close(q,got.fds[i]));
      stop_collect(p);
      CHECK(!pipe->revoked[0]&&!pipe->revoked[1]&&pipe->open[0]&&pipe->open[1]&&r->references==1&&w->references==2);
      desktop_select(tb);pipe_used(box,0,1,5);
      stop_collect(box);desktop_select(tq);CHECK(!desktop_close(q,link[1]));
      stop_collect(q);desktop_snapshot(&l);CHECK(!l.descriptions&&!l.pages&&!l.channels&&!l.messages); }
    /* 3. Still queued for the receiver when the sender ends: the receiver
     *    takes the message afterwards and uses the ends. */
    { struct process *p,*q;struct proc_thread *t=make_process(proc_supervisor(),&p),*tq=make_process(proc_supervisor(),&q);
      desktop_select(t);CHECK(!channel_connect(p,q,link));
      struct channel *pipe=new_pipe(p,fds,&r,&w);
      m=(struct ciuki_message){.length=1,.data={'r'},.fd_count=3,.fds={fds[0],fds[1],fds[1]}};
      desktop_message(p,&m);CHECK(!channel_send(p,link[0],BUFFER,0));
      stop_collect(p);
      CHECK(!pipe->revoked[0]&&!pipe->revoked[1]&&pipe->open[0]&&pipe->open[1]&&r->references==1&&w->references==2);
      desktop_select(tq);CHECK(channel_recv(q,link[1],BUFFER,0)==1);CHECK(!ua_read(q->memory,&got,BUFFER,sizeof(got)));
      CHECK(got.fd_count==3&&desktop_fd(q,got.fds[0])==r&&desktop_fd(q,got.fds[1])==w&&desktop_fd(q,got.fds[2])==w);
      pipe_used(q,got.fds[0],got.fds[1],got.fds[2]);
      CHECK(!channel_recv(q,link[1],BUFFER,0));CHECK(!desktop_close(q,link[1]));
      stop_collect(q);desktop_snapshot(&l);CHECK(!l.descriptions&&!l.pages&&!l.channels&&!l.messages); }
    /* 4. Revocation is kept where nobody of the credential holds the side.
     *    The test keeps one reference to each end (what a kernel user of the
     *    end holds) to look at the side after its creator's descriptors went. */
    uint8_t byte=0;
    { /* a. no other holder; b. queued on an endpoint of the ending process itself */
      struct process *p;struct proc_thread *t=make_process(proc_supervisor(),&p);desktop_select(t);
      struct desktop_description *r2,*w2;int32_t own[2],pair[2];
      struct channel *pipe=new_pipe(p,fds,&r,&w),*queued=new_pipe(p,own,&r2,&w2);
      CHECK(!channel_pair(p,pair));
      m=(struct ciuki_message){.fd_count=2,.fds={own[0],own[1]}};desktop_message(p,&m);CHECK(!channel_send(p,pair[0],BUFFER,0));
      r->object.retain(&r->object);w->object.retain(&w->object);r2->object.retain(&r2->object);w2->object.retain(&w2->object);
      stop_collect(p);
      CHECK(pipe->revoked[0]&&pipe->revoked[1]&&queued->revoked[0]&&queued->revoked[1]);
      CHECK(r->references==1&&w->references==1&&r2->references==1&&w2->references==1);
      CHECK(channel_pipe_kernel_rw(r,&byte,1,false,0,0)==-EACCES&&channel_pipe_kernel_rw(w,&byte,1,true,0,0)==-EACCES);
      r->object.release(&r->object);w->object.release(&w->object);r2->object.release(&r2->object);w2->object.release(&w2->object);
      desktop_snapshot(&l);CHECK(!l.descriptions&&!l.pages&&!l.channels&&!l.messages); }
    { /* c. the only other holder has another credential */
      struct process *p,*q;struct proc_thread *t=make_process(proc_supervisor(),&p),*tq=make_process(proc_supervisor(),&q);
      desktop_select(t);CHECK(!channel_connect(p,q,link));
      struct channel *pipe=new_pipe(p,fds,&r,&w);
      m=(struct ciuki_message){.fd_count=2,.fds={fds[0],fds[1]}};desktop_message(p,&m);CHECK(!channel_send(p,link[0],BUFFER,0));
      desktop_select(tq);CHECK(channel_recv(q,link[1],BUFFER,0)==1);CHECK(!ua_read(q->memory,&got,BUFFER,sizeof(got)));
      uint32_t uid=q->subject->credential.uid;q->subject->credential.uid=uid+1;
      stop_collect(p);
      CHECK(pipe->revoked[0]&&pipe->revoked[1]);
      q->subject->credential.uid=uid;desktop_select(tq);
      CHECK(pipe_syscall(CIUKI_SYS_READ,got.fds[0],BUFFER+1024,32)==-EACCES);   /* revoked for good, also for the old credential */
      CHECK(pipe_syscall(CIUKI_SYS_WRITE,got.fds[1],BUFFER+1024,1)==-EACCES);
      CHECK(!channel_pipe_end(desktop_fd(q,got.fds[0]),false,q)&&!channel_pipe_end(desktop_fd(q,got.fds[1]),true,q));
      CHECK(!desktop_close(q,got.fds[0])&&!desktop_close(q,got.fds[1])&&!desktop_close(q,link[1]));
      stop_collect(q);desktop_snapshot(&l);CHECK(!l.descriptions&&!l.pages&&!l.channels&&!l.messages); }
    { /* d. the only other holder is no longer live (it is ending too, as every member of a session that closes) */
      struct process *p,*q;struct proc_thread *t=make_process(proc_supervisor(),&p),*tq=make_process(proc_supervisor(),&q);
      desktop_select(t);CHECK(!channel_connect(p,q,link));
      struct channel *pipe=new_pipe(p,fds,&r,&w);
      m=(struct ciuki_message){.fd_count=2,.fds={fds[0],fds[1]}};desktop_message(p,&m);CHECK(!channel_send(p,link[0],BUFFER,0));
      desktop_select(tq);CHECK(channel_recv(q,link[1],BUFFER,0)==1);
      g_current=&controller;proc_stop(q,37,0);
      CHECK(!pipe->revoked[0]&&!pipe->revoked[1]);                              /* not its creator: nothing changes yet */
      proc_stop(p,37,0);
      CHECK(pipe->revoked[0]&&pipe->revoked[1]);
      proc_collect();desktop_snapshot(&l);CHECK(!l.descriptions&&!l.pages&&!l.channels&&!l.messages); }
    puts("PASS pipe creator exit: ends inherited, received or still queued for a live process of the same credential outlive their creator (read, write, EOF, onward inheritance, reclamation); sides held by nobody, by an ending endpoint, by another credential or by a process that is not live are revoked");
}
int main(void)
{
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);controller.state=T_RUNNING;g_current=&controller;proc_init();
    native_pipes();CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);
    pipe_attachments();CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);
    pipe_attachment_waits();CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);
    pipe_creator_exit();CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);free(ram);return 0;
}
