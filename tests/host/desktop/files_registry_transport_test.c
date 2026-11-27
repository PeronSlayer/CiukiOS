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
static unsigned calls,legacy_calls;
static int cause;
int reg_remote_win32(struct reg_remote *r,const void *in,size_t n,void *out,size_t cap,size_t *used)
{
    assert(r->fd==-1);assert(in && n>=sizeof(struct w32r_request)+2 && cap>=sizeof(struct w32r_reply));calls++;
    if(cause) { errno=cause;return -1; }
    *(struct w32r_reply *)out=(struct w32r_reply){.version=1};*used=sizeof(struct w32r_reply);return 0;
}
uint32_t ciuki_syscall(uint32_t a,uint32_t b,uint32_t c,uint32_t d,uint32_t e,uint32_t f,uint32_t g)
{ (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;legacy_calls++;return 1; }
int ciuki_channel_send(int fd,const struct ciuki_message *m,unsigned f) { (void)fd;(void)m;(void)f;assert(0);return -1; }
int ciuki_channel_recv(int fd,struct ciuki_message *m,unsigned f) { (void)fd;(void)m;(void)f;assert(0);return -1; }
int main(void)
{
    struct { struct w32r_request h;char empty[2]; } in={.h={.version=1,.op=W32R_OPEN,.path_bytes=1,.name_bytes=1}};
    struct w32r_reply out;uint32_t used=99;
    assert(!files_registry_exchange(&in,sizeof(in.h)+2,&out,sizeof(out),&used) && used==sizeof(out));
    const int causes[]={EACCES,ENOMEM,EINVAL,EPIPE,EROFS,ENOSPC,EBUSY,ENAMETOOLONG,EMFILE};
    const uint32_t errors[]={5,8,87,1062,19,112,170,206,4};
    for(unsigned i=0;i<sizeof(causes)/sizeof(*causes);i++) { cause=causes[i];assert(files_registry_exchange(&in,sizeof(in.h)+2,&out,sizeof(out),&used)==errors[i] && !used); }
    assert(calls==1+sizeof(causes)/sizeof(*causes) && !legacy_calls);
    cause=0;in.h.op=W32R_PROFILE_ACQUIRE;
    assert(files_registry_exchange(&in,sizeof(in.h)+2,&out,sizeof(out),&used)==1062 && legacy_calls==1);
    puts("PASS fx-filesops registry transport: HKCR to REGISTRY broker, known errors retained, undo lease stays on session service");return 0;
}
