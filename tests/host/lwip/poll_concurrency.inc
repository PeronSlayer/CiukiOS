/* The img18 installer opens three folders while shell workers already wait.
 * Exercise the production syscall, capture, pins and cleanup concurrently.
 * SPDX-License-Identifier: GPL-2.0-only */
struct poll_job {
    uint32_t pointer;
    int result;
    _Atomic bool done;
    _Atomic bool interrupted;
};
static void *poll_job_run(void *arg)
{
    struct poll_job *job=arg;
    poll_interrupted=&job->interrupted;
    job->result=call(CIUKI_SYS_POLL,job->pointer,1,10000,0);
    CHECK(!thread.cleanup && !thread.operation);
    atomic_store(&job->done,true);
    poll_interrupted=NULL;
    return NULL;
}
static jmp_buf poll_abandon_jump;
static unsigned poll_outer_abandons;
static void poll_outer_cleanup(void *arg)
{
    CHECK(arg==&poll_outer_abandons);poll_outer_abandons++;
}
static void poll_abandon_on_wait(void)
{
    /* A Ciuki teardown invokes cleanup while the suspended kernel stack is
     * still live. pthread_cancel instead unwinds it before an outer handler. */
    signal_hook=NULL;cancelled_user(NULL);
    longjmp(poll_abandon_jump,1);
}
static void concurrent_poll_tests(void)
{
    enum { WAITERS=24 };
    CHECK(!live_pins);
    for (unsigned round=0;round<3;round++) {
        int fd=net_socket_create(&client,AF_INET,SOCK_DGRAM,0);CHECK(fd>=0);
        pthread_t tasks[WAITERS];struct poll_job jobs[WAITERS]={0};
        for (unsigned i=0;i<WAITERS;i++) {
            jobs[i].pointer=4096+i*sizeof(struct ciuki_pollfd);
            struct ciuki_pollfd query={fd,POLLIN,0};
            memcpy(user+jobs[i].pointer,&query,sizeof(query));
            CHECK(!pthread_create(&tasks[i],NULL,poll_job_run,&jobs[i]));
        }
        uint64_t deadline=cu_now()+3000;
        while (live_pins!=WAITERS) {
            for (unsigned i=0;i<WAITERS;i++) CHECK(!atomic_load(&jobs[i].done));
            CHECK(cu_now()<deadline);cu_sleep(1);
        }
        cu_sleep(10);
        for (unsigned i=0;i<WAITERS;i++) CHECK(!atomic_load(&jobs[i].done));
        /* Neither all eight copied-I/O buffers nor all sixteen captures may
         * be consumed by the waiters. Normal socket syscalls still work. */
        int extra=net_socket_create(&client,AF_INET,SOCK_DGRAM,0);CHECK(extra>=0);
        struct ciuki_socket_io io={.size=sizeof(io),.version=1,.fd=extra,
            .buffer=12288,.bytes=1,.flags=MSG_DONTWAIT};
        memcpy(user+8192,&io,sizeof(io));
        CHECK(call(CIUKI_SYS_RECVFROM,8192,0,0,0)==-EAGAIN);
        CHECK(!file_close(&client,extra));
        if (round==1) {
            for (unsigned i=0;i<WAITERS;i++) atomic_store(&jobs[i].interrupted,true);
            net_fd_changed(&client,CIUKI_OPEN_MAX);
            for (unsigned i=0;i<WAITERS;i++) { CHECK(!pthread_join(tasks[i],NULL));CHECK(jobs[i].result==-EINTR); }
            CHECK(!file_close(&client,fd));
        } else {
            CHECK(!file_close(&client,fd));
            int reused=net_socket_create(&client,AF_INET,SOCK_DGRAM,0);CHECK(reused==fd);
            for (unsigned i=0;i<WAITERS;i++) {
                CHECK(!pthread_join(tasks[i],NULL));CHECK(jobs[i].result==1);
                struct ciuki_pollfd out;memcpy(&out,user+jobs[i].pointer,sizeof(out));
                CHECK(out.revents==POLLNVAL);
            }
            CHECK(!file_close(&client,reused));
        }
        CHECK(!live_pins);drain();CHECK(!net_socket_count());
    }
    int fd=net_socket_create(&client,AF_INET,SOCK_DGRAM,0);CHECK(fd>=0);
    struct ciuki_pollfd query={fd,POLLIN,0};memcpy(user+4096,&query,sizeof(query));
    for (unsigned owned=0;owned<2;owned++) {
        if (owned) { thread.cleanup=poll_outer_cleanup;thread.operation=&poll_outer_abandons; }
        signal_hook=poll_abandon_on_wait;
        if (!setjmp(poll_abandon_jump)) {
            if (owned) (void)net_poll(&client,&query,1,10000,NULL);
            else (void)call(CIUKI_SYS_POLL,4096,1,10000,0);
            CHECK(false);
        }
        CHECK(!thread.cleanup && !thread.operation && !live_pins && !signal_hook);
    }
    CHECK(poll_outer_abandons==1);
    CHECK(!file_close(&client,fd));drain();CHECK(!net_socket_count());
    puts("PASS q3logoff: 24 simultaneous poll syscalls, close/reuse, interruption, abandoned wait, repeat, zero pins/sockets retained");
}
