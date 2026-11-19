/* Production nw2 protected storage, hashes and cp adapter. SPDX-License-Identifier: MIT */
#include "provider.h"
#include "share.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
static struct cp_provider_request q;
static struct cp_provider_view v;
static struct ns_config c;
static void clean_secrets(void)
{ for(unsigned i=0;i<15;i++)assert(!q.old_password[i] && !q.password[i] && !q.confirm[i]); }
static void change(unsigned full,const char *old,const char *next,const char *confirm)
{
    q=(struct cp_provider_request){.operation=CP_PROVIDER_PASSWORD,.view=v,.full=full};
    strcpy(q.share,"DATA");strcpy(q.old_password,old);strcpy(q.password,next);strcpy(q.confirm,confirm);
}
int main(int argc,char **argv)
{
    assert(argc==2 && cp_provider_available());const char *path=argv[1];
    ns_defaults(&c);c.files=1;c.shares[0]=(struct ns_share){.present=1,.access=NS_PASSWORD,.read_set=1,.full_set=1,.name="DATA",.path="/data"};
    assert(!ns_lm_hash("Read-Old",c.shares[0].read_hash));assert(!ns_lm_hash("Full-Old",c.shares[0].full_hash));
    assert(!ns_save(path,&c));q.operation=CP_PROVIDER_READ;assert(!cp_provider_run(path,&q,&v));
    assert(v.count==2 && v.owner==(uint32_t)getuid() && !strcmp(v.resources[0].share,"DATA"));
    unsigned initial=v.generation;
    change(0,"wrong","Read-New","Read-New");assert(cp_provider_run(path,&q,&v)==-EACCES);clean_secrets();
    assert(!ns_load(path,&c) && c.generation==initial);
    change(0,"Read-Old","Read-New","other");assert(cp_provider_run(path,&q,&v)==-EINVAL);clean_secrets();
    change(0,"read-old","Read-New","Read-New");assert(!cp_provider_run(path,&q,&v));clean_secrets();
    assert(v.generation==initial+1 && !ns_load(path,&c));
    uint8_t hash[16],reply[24],challenge[8]={1,2,3,4,5,6,7,8};
    assert(!ns_lm_hash("Read-New",hash));ns_lm_response(hash,challenge,reply);
    assert(ns_password(c.shares[0].read_hash,challenge,reply,24));
    assert(!ns_lm_hash("Read-Old",hash));ns_lm_response(hash,challenge,reply);
    assert(!ns_password(c.shares[0].read_hash,challenge,reply,24));
    assert(!ns_lm_hash("Full-Old",hash) && !memcmp(c.shares[0].full_hash,hash,16));
    change(1,"Full-Old","Full-New","Full-New");q.view.generation=initial;
    assert(cp_provider_run(path,&q,&v)==-EAGAIN && v.generation==initial+1);clean_secrets();
    change(1,"Full-Old","Full-New","Full-New");assert(!cp_provider_run(path,&q,&v));clean_secrets();
    q=(struct cp_provider_request){.operation=CP_PROVIDER_CONFIGURE,.view=v};q.view.files=0;q.view.printers=1;q.view.browse=0;
    strcpy(q.view.computer,"CIUKI-TEST");strcpy(q.view.workgroup,"DOGS");q.view.wins[0]=0x0100000a;q.view.wins[1]=0x0200000a;
    assert(!cp_provider_run(path,&q,&v));assert(!ns_load(path,&c));
    assert(!c.files && c.printers && !c.browse && c.wins[0]==0x0100000a && !strcmp(c.workgroup,"DOGS"));
    assert(!ns_lm_hash("Full-New",hash) && !memcmp(c.shares[0].full_hash,hash,16));
    unsigned generation=c.generation;
    q.view=v;strcpy(q.view.computer,"invalid/name");assert(cp_provider_run(path,&q,&v)==-EINVAL);
    assert(!ns_load(path,&c) && c.generation==generation);
    q.view=v;q.view.owner++;assert(cp_provider_run(path,&q,&v)==-EACCES);
    change(0,"Read-New","Read-Last","Read-Last");strcpy(q.share,"GONE");assert(cp_provider_run(path,&q,&v)==-ENOENT);clean_secrets();
    /* The public machine record never contains any hash, and both PWL
     * slots survive generation changes through the actual nw2 storage. */
    FILE *f=fopen(path,"rb");assert(f && fread(&c,1,sizeof(c),f)==sizeof(c) && !fclose(f));
    for(unsigned i=0;i<NS_SHARES;i++)for(unsigned j=0;j<16;j++)assert(!c.shares[i].read_hash[j] && !c.shares[i].full_hash[j]);
    assert(!ns_load(path,&c));c.owner++;assert(ns_save(path,&c)<0 && errno==EACCES);
    q=(struct cp_provider_request){.operation=CP_PROVIDER_READ};assert(!cp_provider_run(path,&q,&v));
    assert(v.owner==(uint32_t)getuid() && v.generation==generation);
    /* fx-gap61 (SS-2): Passwords > Remote Administration (share-level). File sharing is off here. */
    assert(!v.remote_admin);
    q=(struct cp_provider_request){.operation=CP_PROVIDER_REMOTE_ADMIN,.view=v};q.view.remote_admin=1;strcpy(q.password,"Admin-1");strcpy(q.confirm,"Admin-1");
    assert(cp_provider_run(path,&q,&v)==-ENOTCONN);clean_secrets();
    q=(struct cp_provider_request){.operation=CP_PROVIDER_CONFIGURE,.view=v};q.view.files=1;assert(!cp_provider_run(path,&q,&v));
    q=(struct cp_provider_request){.operation=CP_PROVIDER_REMOTE_ADMIN,.view=v};q.view.remote_admin=1;strcpy(q.password,"Admin-1");strcpy(q.confirm,"Admin-2");
    assert(cp_provider_run(path,&q,&v)==-EINVAL);clean_secrets();
    q=(struct cp_provider_request){.operation=CP_PROVIDER_REMOTE_ADMIN,.view=v};q.view.remote_admin=1;assert(cp_provider_run(path,&q,&v)==-EINVAL);
    q=(struct cp_provider_request){.operation=CP_PROVIDER_REMOTE_ADMIN,.view=v};q.view.remote_admin=1;strcpy(q.password,"Admin-1");strcpy(q.confirm,"Admin-1");
    assert(!cp_provider_run(path,&q,&v));clean_secrets();
    assert(v.remote_admin && !ns_load(path,&c));
    int admin=ns_share_find(&c,"ADMIN$"),drive=ns_share_find(&c,"C$");
    assert(admin>=0 && drive>=0 && admin!=drive);
    for(int k=0;k<2;k++) {
        const struct ns_share *s=&c.shares[k ? drive : admin];
        assert(s->type==NS_DISK && s->access==NS_PASSWORD && s->full_set && !s->read_set && !strcmp(s->path,k ? "/" : "/Windows"));
        assert(!ns_lm_hash("ADMIN-1",hash));ns_lm_response(hash,challenge,reply);assert(ns_password(s->full_hash,challenge,reply,24));
    }
    assert(v.count==4);   /* DATA read/full and the two full-access remote administration passwords */
    /* A second enable changes the password in place (no duplicate shares). */
    q=(struct cp_provider_request){.operation=CP_PROVIDER_REMOTE_ADMIN,.view=v};q.view.remote_admin=1;strcpy(q.password,"Admin-2");strcpy(q.confirm,"Admin-2");
    assert(!cp_provider_run(path,&q,&v));clean_secrets();assert(!ns_load(path,&c));
    unsigned present=0;for(unsigned i=0;i<NS_SHARES;i++)present+=c.shares[i].present;assert(present==3);
    /* Off removes both; a full share table is refused with ENOSPC and nothing changes. */
    q=(struct cp_provider_request){.operation=CP_PROVIDER_REMOTE_ADMIN,.view=v};q.view.remote_admin=0;assert(!cp_provider_run(path,&q,&v));
    assert(!v.remote_admin && !ns_load(path,&c) && ns_share_find(&c,"ADMIN$")<0 && ns_share_find(&c,"C$")<0 && ns_share_find(&c,"DATA")>=0);
    for(unsigned i=1;i<NS_SHARES;i++){c.shares[i]=(struct ns_share){.present=1,.access=NS_FULL,.path="/data"};snprintf(c.shares[i].name,13,"S%u",i);}
    assert(!ns_save(path,&c));q=(struct cp_provider_request){.operation=CP_PROVIDER_READ};assert(!cp_provider_run(path,&q,&v));
    q=(struct cp_provider_request){.operation=CP_PROVIDER_REMOTE_ADMIN,.view=v};q.view.remote_admin=1;strcpy(q.password,"Admin-1");strcpy(q.confirm,"Admin-1");
    assert(cp_provider_run(path,&q,&v)==-ENOSPC);clean_secrets();assert(!ns_load(path,&c) && ns_share_find(&c,"ADMIN$")<0);
    puts("PASS provider remote administration: ADMIN$ and C$ with one full-access password, files required, replace in place, off, slot refusal");
    puts("PASS provider: old-password proof, independent SMB response, protected PWL, owner/stale/validation refusal, services/WINS, no public hashes, secret erasure");
}
