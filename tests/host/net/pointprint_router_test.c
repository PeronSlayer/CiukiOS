/* Real router + fixed runtime boundary; deterministic provider checks
 * identity-specific credentials and connection ownership. SPDX-License-Identifier: MIT */
#include <ciuki/kernel.h>
#include <ciuki/security.h>
#include "../../../src/kernel/fs/network_runtime.h"
#include "../../../apps/libprint/pointprint.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct security_subject { struct np_identity identity; int live; };
static unsigned allocations, opened, closed, discovered;
static int fail, revoke;
static struct security_subject *active;
struct task *g_current;
static const struct vfs_request *request_context;
static unsigned pauses;
void task_sleep_ms(uint32_t ms) {assert(ms==1);pauses++;}
const struct vfs_request *fs_request_current(void) {return request_context;}
void fs_request_enter(struct fs_request_scope *s,const struct vfs_request *r)
{s->request=request_context;request_context=r;}
void fs_request_leave(struct fs_request_scope *s) {request_context=s->request;}
int vfs_request_check(const struct vfs_request *r)
{
    if(!r)return 0;
    if(r->cancelled && r->cancelled(r->arg))return -VFS_ECANCELLED;
    return r->now && r->now(r->arg)>=fs_request_deadline(r) ? -VFS_ETIMEOUT : 0;
}
int fs_request_check(void) {return vfs_request_check(request_context);}
void *fs_contig_alloc(size_t n) {void *p=calloc(1,n);if(p)allocations++;return p;}
void fs_contig_free(void *p,size_t n) {(void)n;if(p){assert(allocations);allocations--;free(p);}}
int network_identity(const struct security_subject *s,struct np_identity *out)
{if(!s || !s->live)return -EACCES;*out=s->identity;return 0;}
int network_session_restore(struct vfs *v,const struct security_subject *s)
{
    (void)v;(void)s;
    assert(request_context && request_context->pause);
    unsigned before=pauses;
    request_context->pause(request_context->arg);
    assert(pauses==before+1);
    return 0;
}
int copy_from_user(void *p,uint32_t a,uint32_t n) {(void)p;(void)a;(void)n;return -EFAULT;}
int copy_to_user(uint32_t a,const void *p,uint32_t n) {(void)p;(void)a;(void)n;return -EFAULT;}
static int accepts(const char *p) {return p[0]=='\\' && p[1]=='\\';}
struct connection {char user[128];};
static int connect_peer(void *v,const struct np_mapping *m,const char *password,void **out)
{
    (void)v;
    assert(!strcmp(m->target,"\\\\server\\IPC$") && !m->letter && !m->flags);
    assert(!strcmp(m->user,active->identity.uid==1000 ? "first" : "second"));
    assert(!strcmp(password,active->identity.uid==1000 ? "secret-one" : "secret-two"));
    if(fail==1)return -EACCES;
    struct connection *c=calloc(1,sizeof(*c));assert(c);strcpy(c->user,m->user);*out=c;opened++;
    return 0;
}
static void disconnect_peer(void *v) {assert(v);closed++;free(v);}
static int stat_peer(void *v,const char *p,struct np_info *i) {(void)v;(void)p;(void)i;assert(0);return -EIO;}
static int list_peer(void *v,const char *p,np_emit f,void *arg) {(void)v;(void)p;(void)f;(void)arg;assert(0);return -EIO;}
static int open_peer(void *v,const char *p,unsigned f,uint32_t *h,struct np_info *i) {(void)v;(void)p;(void)f;(void)h;(void)i;assert(0);return -EIO;}
static int close_peer(void *v,uint32_t f) {(void)v;(void)f;assert(0);return -EIO;}
static int io_peer(void *v,uint32_t f,uint64_t o,void *p,unsigned n,bool w) {(void)v;(void)f;(void)o;(void)p;(void)n;(void)w;assert(0);return -EIO;}
static int truncate_peer(void *v,uint32_t f,uint64_t n) {(void)n;return close_peer(v,f);}
static int mutate_peer(void *v,unsigned op,const char *p,const char *q,const struct np_info *i) {(void)v;(void)op;(void)p;(void)q;(void)i;assert(0);return -EIO;}
static int lock_peer(void *v,uint32_t f,uint64_t o,uint64_t n,bool x,bool u) {(void)o;(void)n;(void)x;(void)u;return close_peer(v,f);}
static int discover(void *v,const char *queue,unsigned kind,struct pp_metadata *m)
{
    struct connection *c=v;assert(c && !strcmp(queue,"LASER"));assert(kind==1 || kind==2);discovered++;
    strcpy(m->model,"Authored Laser Printer");strcpy(m->environment,"Windows 4.0");
    if(revoke)active->live=0;
    if(fail==2)return -ECANCELED;
    if(fail==3)return PP_MODEL_ONLY;
    if(fail==4)return -EPROTO;
    if(fail==5)return 123;
    if(fail==6) {strcpy(m->source,"must not be projected");m->count=128;return PP_MODEL_ONLY;}
    if(fail==7) {memset(m->model,'x',sizeof(m->model));return PP_MODEL_ONLY;}
    m->peer=kind==1 ? PP_NT : PP_WIN98;
    strcpy(m->source,kind==1 ? "\\\\server\\print$\\win40\\0" : "\\\\server\\PRINTER$");
    strcpy(m->driver,"authored.drv");strcpy(m->data,"authored.drv");strcpy(m->config,"authored.drv");
    strcpy(m->datatype,"RAW");m->count=1;strcpy(m->files[0].name,"authored.drv");
    return 0;
}
static unsigned probes, probe_level=1;
static int probe_fail;
static int security(void *v,const char *target,unsigned *level)
{
    (void)v;assert(!strcmp(target,"\\\\server\\LASER") || !strcmp(target,"\\\\server\\print$"));probes++;
    if(revoke)active->live=0;
    if(probe_fail)return probe_fail;
    *level=probe_level;return 0;
}
static const struct np_ops ops={"test",accepts,connect_peer,disconnect_peer,stat_peer,list_peer,open_peer,close_peer,
    io_peer,close_peer,truncate_peer,mutate_peer,lock_peer,NULL,NULL};
static void request(struct ciuki_print_discovery *q,unsigned kind)
{
    memset(q,0,sizeof(*q));q->version=1;q->size=sizeof(*q);q->kind=kind;strcpy(q->target,"\\\\server\\LASER");
}
static void no_output(const struct ciuki_print_discovery *q)
{
    assert(!q->result);
    const uint8_t *p=(void *)&q->revision;
    for(size_t i=0;i<sizeof(*q)-__builtin_offsetof(struct ciuki_print_discovery,revision);i++)assert(!p[i]);
}
int main(void)
{
    struct np_router *r=calloc(1,sizeof(*r));struct vfs *v=calloc(1,sizeof(*v));
    struct ciuki_print_discovery *q=malloc(sizeof(*q));assert(r && v && q);v->network=r;
    np_init(r,(struct np_host){0});assert(!np_register(r,&ops,NULL));assert(!np_print_register(r,"test",discover));
    assert(np_security_register(r,"nobody",security)==-ENOENT && !np_security_register(r,"test",security));
    struct security_subject first={{1000,5},1},second={{1001,6},1};
    struct np_cached *entry=calloc(1,sizeof(*entry));assert(entry);
    entry->type=NP_CACHE_NETWORK;strcpy(entry->resource,"\\\\server\\IPC$");
    entry->uid=1000;entry->session=5;strcpy(entry->user,"first");strcpy(entry->password,"secret-one");
    assert(!np_cache_unlock(r,first.identity,entry,1));
    entry->uid=1001;entry->session=6;strcpy(entry->user,"second");strcpy(entry->password,"secret-two");
    assert(!np_cache_unlock(r,second.identity,entry,1));free(entry);
    for(unsigned user=0;user<2;user++)for(unsigned kind=1;kind<=2;kind++) {
        active=user ? &second : &first;request(q,kind);assert(!network_print_control(v,active,q));
        assert(q->result==CIUKI_PRINT_DISCOVERY_FILES && q->count==1 && !strcmp(q->files[0],"authored.drv"));
        assert(opened==closed);
        struct np_mapping mapping;bool connected;
        assert(np_query_resource(r,active->identity,0,&mapping,&connected)==-ENOENT);
    }
    active=&first;
    for(fail=1;fail<=7;fail++) {
        static const int errors[]={0,-EACCES,-ECANCELED,0,-EPROTO,-EPROTO,0,-EPROTO};
        request(q,1);assert(network_print_control(v,active,q)==errors[fail]);assert(opened==closed);
        if(fail==3 || fail==6) {assert(q->result==CIUKI_PRINT_DISCOVERY_MODEL_ONLY && !q->count && !q->source[0]);}
        else no_output(q);
    }
    fail=0;revoke=1;request(q,1);assert(network_print_control(v,active,q)==-EACCES);no_output(q);assert(opened==closed);
    revoke=0;first.live=1;
    unsigned before=discovered;
    for(unsigned bad=0;bad<6;bad++) {
        request(q,1);
        if(bad==0)q->result=1;
        if(bad==1)q->files[127][63]=1;
        if(bad==2)q->kind=3;
        if(bad==3)strcpy(q->target,"\\\\server\\LASER\\other");
        if(bad==4)strcpy(q->target,"\\\\server\\..");
        if(bad==5)memset(q->target,'x',sizeof(q->target));
        assert(network_print_control(v,active,q)==-EINVAL);no_output(q);assert(discovered==before);
    }
    /* Server security probe (Windows 98 Enter Network Password): negotiate-only, identity-bound, no connection kept. */
    {
        unsigned level=9;active=&first;probes=0;
        assert(!network_print_security(v,active,"\\\\server\\LASER",&level) && level==1 && probes==1 && opened==closed);
        probe_level=0;assert(!network_print_security(v,active,"\\\\server\\print$",&level) && !level && probes==2);
        probe_level=1;probe_fail=-EOPNOTSUPP;level=9;
        assert(network_print_security(v,active,"\\\\server\\LASER",&level)==-EOPNOTSUPP && !level);
        probe_fail=-ETIMEDOUT;assert(network_print_security(v,active,"\\\\server\\LASER",&level)==-ETIMEDOUT && !level);
        probe_fail=0;revoke=1;level=9;
        assert(network_print_security(v,active,"\\\\server\\LASER",&level)==-EACCES && !level);
        revoke=0;first.live=1;unsigned before_probes=probes;
        static const char *const bad[]={"\\\\server","\\\\server\\","\\\\\\LASER","\\\\server\\LA/SER","\\\\server\\..","\\\\.\\LASER","server\\LASER","\\\\server\\LASER\\x"};
        for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++){level=9;assert(network_print_security(v,active,bad[i],&level)==-EINVAL && !level);}
        assert(network_print_security(v,active,NULL,&level)==-EINVAL && probes==before_probes);
        active=&second;second.live=0;level=9;
        assert(network_print_security(v,active,"\\\\server\\LASER",&level)==-EACCES && !level && probes==before_probes);
        second.live=1;active=&first;
    }
    request(q,1);active=&second;np_logoff(r,second.identity);
    assert(network_print_control(v,active,q)==-EACCES);no_output(q);assert(opened==closed);
    np_destroy(r);assert(!allocations);free(q);free(v);free(r);
    puts("PASS session-bound discovery, private IPC lifecycle, credentials and revocation");
}
