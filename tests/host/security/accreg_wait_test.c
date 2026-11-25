/* fx-accreg: production REGISTRY loop; only channel/broker boundaries faked. MIT */
#include "../../../apps/registry/server.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
static struct rb_server server;
static uint64_t tick=100,dirty=UINT64_MAX;
static unsigned waited,mode,queued;
static int job;
uint32_t rb_get32(const void *p) { const unsigned char *b=p;return b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24; }
uint64_t rb_get64(const void *p) { return rb_get32(p)|(uint64_t)rb_get32((const char *)p+4)<<32; }
void rb_put32(void *p,uint32_t n) { unsigned char *b=p;for(unsigned i=0;i<4;i++)b[i]=(unsigned char)(n>>(i*8)); }
void rb_put64(void *p,uint64_t n) { rb_put32(p,(uint32_t)n);rb_put32((char *)p+4,(uint32_t)(n>>32)); }
uint64_t acct_sys_monotonic_ms(void) { return tick; }
int acct_sys_wait_readable(const int *fds,unsigned count,unsigned ms) { (void)fds;(void)count;waited=ms;return 0; }
int acct_sys_channel_send(int fd,const struct ciuki_message *m) { (void)fd;(void)m;return 0; }
int acct_sys_close(int fd) { (void)fd;return 0; }
int acct_sys_channel_recv(int fd,struct ciuki_message *m,int wait)
{
    (void)fd;assert(!wait);if(!queued)return -EAGAIN;queued=0;
    memset(m,0,sizeof(*m));m->length=96;
    rb_put32(m->data,0x31435343);rb_put32(m->data+4,1);rb_put32(m->data+8,64);
    rb_put32(m->data+12,4);rb_put32(m->data+16,RB_CHECKER_BACKUP);rb_put32(m->data+20,1);
    rb_put64(m->data+24,1);rb_put32(m->data+32,1);rb_put32(m->data+36,32);rb_put32(m->data+52,32);
    return 1;
}
int rb_kernel_live(struct rb_kernel *k,uintptr_t lease) { (void)k;(void)lease;return 0; }
int rb_kernel_accept(struct rb_kernel *k,uintptr_t *l,int *fd,uint32_t *gen) { (void)k;(void)l;(void)fd;(void)gen;return -EAGAIN; }
int rb_kernel_listen(struct rb_kernel *k) { (void)k;return 99; }
void rb_kernel_retire(struct rb_kernel *k,uintptr_t l) { (void)k;(void)l; }
uint32_t rb_kernel_peer_pid(struct rb_kernel *k,uintptr_t l) { (void)k;(void)l;return 7; }
int rb_connect(struct rb_broker *b,uintptr_t l,unsigned *s) { (void)b;(void)l;(void)s;return -EAGAIN; }
void rb_disconnect(struct rb_broker *b,unsigned s) { (void)b;(void)s; }
void rb_background_step(struct rb_broker *b) { (void)b; }
int rb_parked_next(struct rb_broker *b) { (void)b;return -1; }
int rb_parked_waiting(const struct rb_broker *b) { (void)b;return job; }
int rb_resume(struct rb_broker *b,unsigned s,void *o,size_t cap,size_t *n) { (void)b;(void)s;(void)o;(void)cap;(void)n;return -EINPROGRESS; }
int rb_exchange(struct rb_broker *b,unsigned slot,unsigned op,const void *in,size_t bytes,void *out,size_t cap,size_t *n)
{
    (void)b;(void)slot;(void)in;(void)bytes;(void)out;(void)cap;assert(op==RB_CHECKER_BACKUP);*n=0;
    if(mode==1) { job=1;return -EINPROGRESS; }
    dirty=tick+2000;return 0;
}
uint64_t wr_directory_deadline(struct wr_server *w) { (void)w;return dirty; }
uint64_t wr_hive_deadline(struct wr_server *w) { (void)w;return UINT64_MAX; }
int main(void)
{
    server.clients[0]=(struct rb_client){.lease=1,.fd=4,.endpoint=1};
    assert(rb_server_wait_ms(&server,tick,0)==RB_WAIT_FOREVER);
    mode=1;queued=1;rb_server_step(&server,RB_WAIT_FOREVER);
    assert(server.clients[0].parked && waited<=RB_JOB_POLL_MS);
    /* A new lazy-commit timer also must shorten the previously infinite wait. */
    memset(&server,0,sizeof(server));job=0;mode=2;queued=1;
    server.clients[0]=(struct rb_client){.lease=1,.fd=4,.endpoint=1};
    struct wr_server win32={0};server.broker.win32=&win32;
    rb_server_step(&server,RB_WAIT_FOREVER);assert(waited==2000);
    server.commit_not_before=tick+4000;
    rb_server_step(&server,RB_WAIT_FOREVER);assert(waited==4000);
    /* Partial request and retained reply deadlines apply in this pass too. */
    server.clients[0].deadline=tick+100;
    rb_server_step(&server,RB_WAIT_FOREVER);assert(waited==100);
    server.clients[0].deadline=0;
    rb_server_step(&server,7);assert(waited==7); /* the caller can bound more tightly */
    /* Truly idle services still have no periodic polling. */
    dirty=UINT64_MAX;rb_server_step(&server,RB_WAIT_FOREVER);assert(waited==RB_WAIT_FOREVER);
    puts("PASS new backup and lazy-commit timers bound the current wait; idle stays event driven");
}
