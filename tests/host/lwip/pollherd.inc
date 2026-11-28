/* fx-pollherd: per-socket poll heads on the real stack (ciuki/pollwait.h;
 * docs/validation/fx-pollherd.md). A datagram for a socket nobody polls
 * wakes no poller; a datagram for a polled socket wakes its poller once;
 * an entry that asked only POLLPRI is skipped by the POLLIN key (Linux
 * pollwake); a poll on two sockets that both receive is woken once. The
 * wake counters are the adapter's (net_poll_stats); a query (timeout 0)
 * registers nothing. Round 2: two blocking receives wait on their own
 * sockets' heads; another socket's datagram reaches neither.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/pollwait.h>
struct herd_job {
    struct ciuki_pollfd fds[2];
    unsigned count;
    int timeout, result;
    _Atomic bool done;
};
static void *herd_poll(void *arg)
{
    struct herd_job *job=arg;
    job->result=net_poll(&client,job->fds,job->count,job->timeout,NULL);
    atomic_store(&job->done,true);
    return NULL;
}
static struct net_poll_stats herd_stats(void) { struct net_poll_stats s; net_poll_stats(&s); return s; }
/* Start `job` on its own thread and return once it sleeps in its own wait. */
static pthread_t herd_start(struct herd_job *job)
{
    struct net_poll_stats before=herd_stats();
    pthread_t t; CHECK(!pthread_create(&t,NULL,herd_poll,job));
    uint64_t end=cu_now()+3000;
    for (;;) {
        struct net_poll_stats now=herd_stats();
        if (now.sleeps>before.sleeps && now.pollers==1) break;
        CHECK(!atomic_load(&job->done) && cu_now()<end); cu_sleep(1);
    }
    cu_sleep(5);
    return t;
}
static void herd_send(int from,unsigned port)
{
    struct ciuki_sockaddr_in to=address(port); char byte='x';
    CHECK(net_socket_io(&client,from,&byte,1,0,&to,true,NULL)==1);
}
static void herd_wait_readable(int fd)
{
    uint64_t end=cu_now()+3000;
    for (;;) {
        struct ciuki_pollfd q={fd,POLLIN,0};
        if (net_poll(&client,&q,1,0,NULL)==1 && (q.revents&POLLIN)) return;
        CHECK(cu_now()<end); cu_sleep(1);
    }
}
/* Round 2: a blocking receive on its own thread. */
struct herd_receive { int fd, result; _Atomic bool done; };
static void *herd_receiver(void *arg)
{
    struct herd_receive *r=arg; char buffer[16];
    r->result=net_socket_io(&client,r->fd,buffer,sizeof(buffer),0,NULL,false,NULL);
    atomic_store(&r->done,true);
    return NULL;
}
static void herd_drain(int fd)
{
    char buffer[16];
    while (net_socket_io(&client,fd,buffer,sizeof(buffer),MSG_DONTWAIT,NULL,false,NULL)>=0) {}
}
static void pollherd_socket_tests(void)
{
    int a=call(CIUKI_SYS_SOCKET,AF_INET,SOCK_DGRAM|SOCK_NONBLOCK,0,0);
    int b=call(CIUKI_SYS_SOCKET,AF_INET,SOCK_DGRAM|SOCK_NONBLOCK,0,0);
    int c=call(CIUKI_SYS_SOCKET,AF_INET,SOCK_DGRAM|SOCK_NONBLOCK,0,0);
    CHECK(a>=0 && b>=0 && c>=0);
    struct ciuki_sockaddr_in pa=address(30110),pb=address(30111);
    CHECK(!net_socket_bind(&client,a,&pa,NULL) && !net_socket_bind(&client,b,&pb,NULL));
    struct net_poll_stats s0=herd_stats(); CHECK(!s0.pollers);

    /* 1. A poller on A; B, which nobody polls, receives: nobody wakes. */
    struct herd_job job={.fds={{a,POLLIN,0}},.count=1,.timeout=3000};
    pthread_t t=herd_start(&job);
    struct net_poll_stats s1=herd_stats();
    herd_send(c,30111); herd_wait_readable(b);
    CHECK(herd_stats().pollers==1); /* the queries above registered nothing */
    cu_sleep(20);
    struct net_poll_stats s2=herd_stats();
    CHECK(!atomic_load(&job.done) && s2.wakes==s1.wakes && s2.sleeps==s1.sleeps);
    /* 2. A receives: its poller wakes once and returns POLLIN. */
    herd_send(c,30110);
    CHECK(!pthread_join(t,NULL) && job.result==1 && job.fds[0].revents==POLLIN);
    struct net_poll_stats s3=herd_stats();
    CHECK(s3.wakes==s2.wakes+1 && !s3.pollers);
    herd_drain(a); herd_drain(b);

    /* 3. Key filter: a poll that asked only POLLPRI is not woken by a
     * datagram (the stack's wake carries POLLIN); it times out. */
    job=(struct herd_job){.fds={{a,POLLPRI,0}},.count=1,.timeout=300};
    t=herd_start(&job);
    struct net_poll_stats s4=herd_stats();
    herd_send(c,30110); herd_wait_readable(a);
    CHECK(!pthread_join(t,NULL) && job.result==0 && !job.fds[0].revents);
    struct net_poll_stats s5=herd_stats();
    CHECK(s5.wakes==s4.wakes && s5.sleeps==s4.sleeps && !s5.pollers);
    herd_drain(a);

    /* 4. One poll on A and B; both receive: one wake. */
    job=(struct herd_job){.fds={{a,POLLIN,0},{b,POLLIN,0}},.count=2,.timeout=3000};
    t=herd_start(&job);
    struct net_poll_stats s6=herd_stats();
    herd_send(c,30110); herd_send(c,30111);
    CHECK(!pthread_join(t,NULL) && job.result>=1 && (job.fds[0].revents==POLLIN || job.fds[1].revents==POLLIN));
    struct net_poll_stats s7=herd_stats();
    CHECK(s7.wakes==s6.wakes+1 && !s7.pollers);
    herd_drain(a); herd_drain(b);

    /* 5. Round 2: the adapter's own blocking calls wait on their socket's
     * head (lwIP select_cb / per-netconn semaphores), not on the shared
     * queue. Two blocking receives on D and E; a datagram for B (no blocked
     * call) reaches neither; one for D reaches D's request only (one event
     * wake) and returns it while E keeps waiting; one for E returns E. */
    int d=call(CIUKI_SYS_SOCKET,AF_INET,SOCK_DGRAM,0,0), e=call(CIUKI_SYS_SOCKET,AF_INET,SOCK_DGRAM,0,0);
    CHECK(d>=0 && e>=0);
    struct ciuki_sockaddr_in pd=address(30112),pe=address(30113);
    CHECK(!net_socket_bind(&client,d,&pd,NULL) && !net_socket_bind(&client,e,&pe,NULL));
    struct herd_receive rd={.fd=d},re={.fd=e};
    pthread_t td,te;
    struct net_poll_stats r0=herd_stats();
    CHECK(!pthread_create(&td,NULL,herd_receiver,&rd) && !pthread_create(&te,NULL,herd_receiver,&re));
    uint64_t end=cu_now()+3000;
    while (herd_stats().request_sleeps<r0.request_sleeps+4) { CHECK(cu_now()<end); cu_sleep(1); }
    cu_sleep(20);
    struct net_poll_stats r1=herd_stats();
    herd_send(c,30111); herd_wait_readable(b); cu_sleep(20);
    struct net_poll_stats r2=herd_stats();
    CHECK(!atomic_load(&rd.done) && !atomic_load(&re.done) && r2.request_event_wakes==r1.request_event_wakes);
    herd_send(c,30112);
    CHECK(!pthread_join(td,NULL) && rd.result==1);
    cu_sleep(20);
    struct net_poll_stats r3=herd_stats();
    CHECK(!atomic_load(&re.done) && r3.request_event_wakes==r2.request_event_wakes+1);
    herd_send(c,30113);
    CHECK(!pthread_join(te,NULL) && re.result==1);
    herd_drain(b);

    CHECK(!file_close(&client,a) && !file_close(&client,b) && !file_close(&client,c));
    CHECK(!file_close(&client,d) && !file_close(&client,e)); drain();
    printf("PASS fx-pollherd sockets: unpolled socket's datagram wakes nobody (wakes %llu->%llu), polled socket wakes its poller once, "
           "POLLPRI-only entry skipped by the POLLIN key, two-socket poll woken once; queries register nothing\n",
           (unsigned long long)s1.wakes,(unsigned long long)s2.wakes);
    printf("PASS fx-pollherd round 2 blocking calls: a datagram for a socket without a blocked call reaches no blocked receive "
           "(event wakes %llu->%llu); one for D wakes D's request only (+1) and E keeps waiting; one for E returns E\n",
           (unsigned long long)r1.request_event_wakes,(unsigned long long)r2.request_event_wakes);
}
