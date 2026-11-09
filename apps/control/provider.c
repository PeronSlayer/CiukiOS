/* SPDX-License-Identifier: MIT */
#include "provider.h"
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#if defined(CP_NETSHARE_HEADER)
#include CP_NETSHARE_HEADER
#define CP_HAS_NETSHARE 1
#elif __has_include("../netshare/share.h")
#include "../netshare/share.h"
#define CP_HAS_NETSHARE 1
#else
#define CP_HAS_NETSHARE 0
#endif
#include "l10n.h"
void cp_provider_wipe(void *p,unsigned long n)
{ volatile unsigned char *s=p;while(n--) *s++=0; }
int cp_provider_available(void) { return CP_HAS_NETSHARE; }
#if CP_HAS_NETSHARE
/* Every password-protected share can list a read and a full password. */
_Static_assert(NS_SHARES*2<=CP_PROVIDER_ROWS,"provider rows hold every share password");
static void publish(const struct ns_config *c,struct cp_provider_view *v)
{
    memset(v,0,sizeof(*v));v->generation=c->generation;v->owner=c->owner;
    memcpy(v->wins,c->wins,sizeof(v->wins));v->files=c->files;v->printers=c->printers;v->browse=c->browse;
    memcpy(v->computer,c->computer,sizeof(v->computer));memcpy(v->workgroup,c->workgroup,sizeof(v->workgroup));
    for(unsigned i=0;i<NS_SHARES;i++) {
        const struct ns_share *s=&c->shares[i];if(!s->present || s->access!=NS_PASSWORD)continue;
        for(unsigned full=0;full<2;full++) {
            if(!(full ? s->full_set : s->read_set))continue;
            struct cp_provider_resource *r=&v->resources[v->count++];
            memcpy(r->share,s->name,sizeof(r->share));r->full=full;
            snprintf(r->label,sizeof(r->label),full ? _("%s (full access password)") : _("%s (read only password)"),s->name);
        }
    }
}
static int execute(const char *path,const struct cp_provider_request *q,struct cp_provider_view *v,struct ns_config *c)
{
    if(ns_load(path,c))return -errno;
    if(c->owner!=(uint32_t)getuid())return -EACCES;
    publish(c,v);
    if(q->operation==CP_PROVIDER_READ)return 0;
    if(q->view.owner!=c->owner)return -EACCES;
    if(q->view.generation!=c->generation)return -EAGAIN;
    if(q->operation==CP_PROVIDER_CONFIGURE) {
        if(q->view.files>1 || q->view.printers>1 || q->view.browse>1 ||
           !memchr(q->view.computer,0,16) || !memchr(q->view.workgroup,0,16))return -EINVAL;
        c->files=(uint8_t)q->view.files;c->printers=(uint8_t)q->view.printers;c->browse=(uint8_t)q->view.browse;
        memcpy(c->wins,q->view.wins,sizeof(c->wins));memcpy(c->computer,q->view.computer,16);memcpy(c->workgroup,q->view.workgroup,16);
    } else if(q->operation==CP_PROVIDER_PASSWORD) {
        if(!memchr(q->share,0,13) || q->full>1 || !memchr(q->old_password,0,15) ||
           !memchr(q->password,0,15) || !memchr(q->confirm,0,15) || !q->password[0] || strcmp(q->password,q->confirm))return -EINVAL;
        int index=ns_share_find(c,q->share);if(index<0)return -ENOENT;
        struct ns_share *s=&c->shares[index];
        if(s->access!=NS_PASSWORD || !(q->full ? s->full_set : s->read_set))return -ENOENT;
        uint8_t old[16]={0},replacement[16]={0};
        int e=ns_lm_hash(q->old_password,old) ? -errno : ns_lm_hash(q->password,replacement) ? -errno : 0;
        unsigned diff=0;const uint8_t *expected=q->full ? s->full_hash : s->read_hash;
        for(unsigned i=0;i<16;i++)diff|=old[i]^expected[i];
        if(!e && diff)e=-EACCES;
        if(!e)memcpy(q->full ? s->full_hash : s->read_hash,replacement,16);
        cp_provider_wipe(old,sizeof(old));cp_provider_wipe(replacement,sizeof(replacement));
        if(e)return e;
    } else return -EINVAL;
    if(ns_save(path,c))return -errno;
    publish(c,v);return 0;
}
#endif
int cp_provider_run(const char *path,struct cp_provider_request *q,struct cp_provider_view *v)
{
    memset(v,0,sizeof(*v));int e=-ENOTSUP;
#if CP_HAS_NETSHARE
    struct ns_config *c=calloc(1,sizeof(*c));
    if(!c)e=-ENOMEM;
    else { e=execute(path,q,v,c);cp_provider_wipe(c,sizeof(*c));free(c); }
#else
    (void)path;
#endif
    cp_provider_wipe(q->old_password,sizeof(q->old_password));cp_provider_wipe(q->password,sizeof(q->password));cp_provider_wipe(q->confirm,sizeof(q->confirm));
    v->error=e;return e;
}
