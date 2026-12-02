/* Registered production SMB provider over authored wire peer.
 * SPDX-License-Identifier: MIT */
#include "smb_peer.h"
#include "../../../src/kernel/fs/network_smb.h"
#include "../../../src/kernel/fs/vfs_network.h"
static unsigned allocations;
void *fs_contig_alloc(size_t n) { void *p=calloc(1,n); if(p) allocations++; return p; }
void fs_contig_free(void *p,size_t n) { (void)n; if(p) { assert(allocations); allocations--; } free(p); }
static struct peer server;
static unsigned opened,closed,begun,saved;
static int transport_open(void *ctx,const struct smb_path *p,struct smb_io *io,void **owner)
{
    assert(ctx==&server && !strcmp(p->server,"SERVER") && !strcmp(p->share,"Share"));
    *io=(struct smb_io){ctx,send_bytes,recv_bytes}; *owner=ctx; opened++; return 0;
}
static void transport_close(void *ctx,void *owner) { assert(ctx==owner && ctx==&server); closed++; }
static void transport_begin(void *ctx,void *owner) { assert(ctx==owner && ctx==&server); begun++; }
static int transport_random(void *ctx,void *out,size_t n)
{ assert(ctx==&server&&n==8);memset(out,0xaa,n);return 0; }
static int save_maps(void *ctx,struct np_identity who,const struct np_mapping *maps,unsigned count)
{ assert(ctx==&server && who.uid==1000 && who.session==7); assert(count<=1); if(count) assert(maps[0].letter=='Z'); saved++; return 0; }
static int found(void *ctx,const char *name,const struct np_info *i)
{ assert(!strcmp(name,"hello") && i->size==5); (*(unsigned *)ctx)++; return 0; }
int main(void)
{
    struct vfs *v=calloc(1,sizeof(*v)); assert(v);
    struct np_smb_transport t={&server,transport_open,transport_close,transport_begin,transport_random};
    assert(!vfs_network_smb_register(v,&t,(struct np_host){.ctx=&server,.save=save_maps}));
    struct np_router *r=v->network; assert(r);
    struct np_identity who={1000,7}, stranger={1001,8};
    struct np_mapping map={.letter='Z',.flags=NP_REMEMBER,.target="\\\\SERVER\\Share",.user="User",.domain="Domain"};
    server.security=3;server.caps=4|8|16|64|512;server.directory=1;server.v2=1;
    assert(!np_map(r,who,&map,"Password") && saved==1 && opened==1);
    struct np_info info;server.directory=0;
    int h=np_open(r,who,"Z:\\file",O_RDONLY,&info); assert(h>0 && info.size==5);
    char bytes[6]={0}; assert(np_io(r,who,h,0x100000009ull,bytes,5,false)==5 && !strcmp(bytes,"hello"));
    assert(np_io(r,stranger,h,0,bytes,5,false)==-EBADF);
    assert(np_disconnect(r,who,'Z',NP_REMEMBER)==-EBUSY);
    assert(!np_flush(r,who,h) && !np_truncate(r,who,h,3));
    assert(!np_lock(r,who,h,0,3,false) && !np_lock(r,who,h,0,3,true));
    assert(!np_close(r,who,h));
    h=np_open(r,who,"\\\\SERVER\\Share\\new",O_CREAT|O_EXCL|O_WRONLY,&info); assert(h>0);
    assert(np_io(r,who,h,0,"world",5,true)==5); assert(!np_close(r,who,h));
    assert(!np_stat(r,who,"Z:\\file",&info) && info.size==5);
    unsigned count=0; assert(!np_list(r,who,"Z:\\",found,&count) && count==2);
    assert(!np_mutate(r,who,0,"Z:\\dir",0,0));
    assert(!np_mutate(r,who,3,"Z:\\old","\\\\SERVER\\Share\\new",0));
    assert(!np_mutate(r,who,1,"Z:\\new",0,0)); assert(!np_mutate(r,who,2,"Z:\\dir",0,0));
    info.modified=1000; assert(!np_mutate(r,who,4,"Z:\\file",0,&info));
    h=np_open(r,who,"Z:\\file",O_WRONLY,&info); assert(h>0); server.fail=1;
    unsigned before=server.commands[0x2f]; assert(np_io(r,who,h,0,"world",5,true)==-ETIMEDOUT);
    bool connected=true;struct np_mapping observed;
    assert(!np_query(r,who,0,&observed,&connected)&&!connected);
    assert(np_handle_check(r,who,h)==-ENOTCONN);
    assert(np_io(r,who,h,0,"world",5,true)==-ENOTCONN && server.commands[0x2f]<=before+1);
    assert(!np_close(r,who,h)); assert(!np_disconnect(r,who,'Z',NP_REMEMBER));
    /* The peer applies a whole write, then drops its reply. The client must
     * report uncertain completion, retire all tokens and never resend it. */
    memset(&server,0,sizeof(server));server.security=3;server.caps=4|8|16|64|512;server.directory=1;server.v2=1;
    assert(!np_map(r,who,&map,"Password"));server.directory=0;
    h=np_open(r,who,"Z:\\file",O_WRONLY,&info);assert(h>0);server.fail=3;
    assert(np_io(r,who,h,0,"world",5,true)==-ECONNRESET);
    assert(server.applied_writes==1&&!memcmp(server.written,"world",5));
    assert(np_io(r,who,h,0,"world",5,true)==-ENOTCONN&&server.applied_writes==1&&server.commands[0x2f]==1);
    assert(np_handle_check(r,who,h)==-ENOTCONN);
    assert(!np_close(r,who,h)&&!np_disconnect(r,who,'Z',NP_REMEMBER));
    /* Windows 98 Enter Network Password: the NEGOTIATE SecurityMode bit picks user name + password (user level) or
     * password only (share level). Nothing but NEGOTIATE is sent; the private session is always closed. */
    memset(&server,0,sizeof(server));server.caps=4|8|16|64|512;
    unsigned level=9,before_opened=opened,before_closed=closed;
    server.security=3;
    assert(!np_server_security(r,who,"\\\\SERVER\\Share",&level) && level==1 && opened==before_opened+1 && closed==before_closed+1);
    server.security=2;
    assert(!np_server_security(r,who,"\\\\SERVER\\Share",&level) && !level && opened==before_opened+2 && closed==before_closed+2);
    assert(server.commands[0x72]==2 && !server.commands[0x73] && !server.commands[0x75]);
    level=9;assert(np_server_security(r,who,"\\\\SERVER",&level)==-EINVAL && !level);
    level=9;assert(np_server_security(r,who,"\\\\SERVER\\Sh/are",&level)==-EINVAL && !level);
    level=9;assert(np_server_security(r,(struct np_identity){1000,0},"\\\\SERVER\\Share",&level)==-EACCES && !level);
    assert(opened==before_opened+2);
    vfs_network_destroy(v);free(v);assert(!allocations && opened==closed && begun>20 && saved==4);
    puts("PASS registered SMB provider: shared maps, UNC, file I/O/metadata/locks/listing, busy disconnect, session isolation and interrupted writes without replay");
}
