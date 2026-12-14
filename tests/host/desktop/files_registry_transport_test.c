/* SPDX-License-Identifier: MIT -- Files routes HKCR through the existing
 * retained-subject REGISTRY broker, without a Win32-personality connection. */
#include "replay_base.h"
#include "../../../apps/files/operations.h"
#include "../../../sdk/libreg/transport.h"
#include "../../../sdk/win32/include/w32/server.h"
#include <ciuki/channel.h>
#include <assert.h>
#include <errno.h>
#include <string.h>
uint32_t files_registry_exchange(const void *,uint32_t,void *,uint32_t,uint32_t *);
uint64_t files_registry_revision(void);
static unsigned calls,legacy_calls,stamp_calls;
static struct reg_remote *remote;
static uint32_t stamp_state=11,stamp_value=17,stamp_error;
static int cause;
int reg_remote_win32(struct reg_remote *r,const void *in,size_t n,void *out,size_t cap,size_t *used)
{
    remote=r;
    assert(r->fd==-1);assert(in && n>=sizeof(struct w32r_request)+2 && cap>=sizeof(struct w32r_reply));calls++;
    if(cause) { errno=cause;return -1; }
    *(struct w32r_reply *)out=(struct w32r_reply){.version=1};*used=sizeof(struct w32r_reply);return 0;
}
uint32_t ciuki_syscall(uint32_t a,uintptr_t b,uint32_t c,uint32_t d,uint32_t e,uint32_t f,uint32_t g)
{
    (void)d;(void)e;(void)f;(void)g;
    if (a==CIUKI_SYS_SECURITY) {
        struct ciuki_security_args *q=(void *)b;
        assert(c==64 && q->version==1 && q->size==64 && q->operation==CIUKI_SECURITY_REGISTRY_CACHE_QUERY && q->endpoint_fd==9);
        stamp_calls++; q->state=stamp_state; q->result=stamp_value; return stamp_error;
    }
    legacy_calls++;return 1;
}
int ciuki_channel_send(int fd,const struct ciuki_message *m,unsigned f) { (void)fd;(void)m;(void)f;assert(0);return -1; }
int ciuki_channel_recv(int fd,struct ciuki_message *m,unsigned f) { (void)fd;(void)m;(void)f;assert(0);return -1; }
int main(void)
{
    struct { struct w32r_request h;char empty[2]; } in={.h={.version=1,.op=W32R_OPEN,.path_bytes=1,.name_bytes=1}};
    struct w32r_reply out;uint32_t used=99;
    assert(!files_registry_revision() && !stamp_calls);
    assert(!files_registry_exchange(&in,sizeof(in.h)+2,&out,sizeof(out),&used) && used==sizeof(out));
    const int causes[]={EACCES,ENOMEM,EINVAL,EPIPE,EROFS,ENOSPC,EBUSY,ENAMETOOLONG,EMFILE};
    const uint32_t errors[]={5,8,87,1062,19,112,170,206,4};
    for(unsigned i=0;i<sizeof(causes)/sizeof(*causes);i++) { cause=causes[i];assert(files_registry_exchange(&in,sizeof(in.h)+2,&out,sizeof(out),&used)==errors[i] && !used); }
    assert(calls==1+sizeof(causes)/sizeof(*causes) && !legacy_calls);
    cause=0;in.h.op=W32R_PROFILE_ACQUIRE;
    assert(files_registry_exchange(&in,sizeof(in.h)+2,&out,sizeof(out),&used)==1062 && legacy_calls==1);
    remote->fd=9; remote->endpoint=11;
    assert(files_registry_revision()==((uint64_t)11<<32|17));
    stamp_state=12; assert(!files_registry_revision()); /* stale endpoint */
    remote->endpoint=12; assert(files_registry_revision()==((uint64_t)12<<32|17));
    stamp_value=0; assert(!files_registry_revision()); /* publication/wrap */
    stamp_value=19; stamp_error=(uint32_t)-EPIPE; assert(!files_registry_revision());
    remote->fd=-1; assert(!files_registry_revision() && stamp_calls==5 && legacy_calls==1);
    puts("PASS fx-uiperf round 4 registry revision: live endpoint, restart, publication and transport failure fence the cache");
    puts("PASS fx-filesops registry transport: HKCR to REGISTRY broker, known errors retained, undo lease stays on session service");return 0;
}
