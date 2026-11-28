/* Independent SMB peer + production router/logon ownership. The provider is
 * included once so this fixture can inspect erasure before allocator release.
 * SPDX-License-Identifier: MIT */
#include "../desktop/replay_base.h"
#define main prior_dfs_main
#include "network_dfs_test.c"
#undef main
#include "../../../src/kernel/fs/network_provider.c"
static uint32_t test_clock=100;
uint32_t fs_host_clock_ms(void) {return test_clock;}
static void *secret_record,*script_record;static unsigned erasures;
static void observe_erased(void *p,size_t n)
{
    if(p!=secret_record && p!=script_record)return;
    const unsigned char *s=p;for(size_t i=0;i<n;i++)assert(!s[i]);erasures++;
    if(p==secret_record)secret_record=NULL;if(p==script_record)script_record=NULL;
}
static struct ciuki_network_logon prepare(struct np_router *r,unsigned attempt,const char *controller)
{
    struct ciuki_network_logon q={.uid=1000,.attempt_lo=attempt};
    strcpy(q.user,"alice");strcpy(q.password,"UnifiedSecret");strcpy(q.controller,controller);
    assert(!np_logon_prepare(r,&q) && !q.password[0] && !q.user[0]);return q;
}
static void bind_logon(struct np_router *r,struct np_identity who,struct ciuki_network_logon *q)
{ assert(!np_logon_bind(r,who,q));assert(!np_logon_bind(r,who,q)); }
static struct ciuki_network_logon query_logon(struct np_router *r,struct np_identity who,unsigned operation)
{
    struct ciuki_network_logon q={.operation=operation};assert(!np_logon_control(r,who,&q));return q;
}
int main(void)
{
    assert(!prior_dfs_main());
    struct vfs *v=calloc(1,sizeof(*v));assert(v);
    struct np_smb_transport t={&server,transport_open,transport_close,0,transport_random};
    assert(!vfs_network_smb_register(v,&t,(struct np_host){.ctx=&server,.save=save_maps}));
    struct np_router *r=v->network;struct np_identity who={1000,7},stranger={1000,8};
    r->logon_flags=CIUKI_NETWORK_LOGON_DOMAIN;strcpy(r->logon_domain,"CORP");
    memset(&server,0,sizeof(server));strcpy(server.logon_script,"scripts\\alice.bat");
    struct ciuki_network_logon q=prepare(r,1,"Pdc");
    assert(q.state==CIUKI_NETWORK_LOGON_VALIDATED && q.total==5 && !q.error && server.logon_calls==1);
    assert(server.opened_on==TID_DATA && server.read_on==TID_DATA && server.closed_on==TID_DATA && closed==opened);
    q=prepare(r,1,"Pdc");assert(server.logon_calls==1);bind_logon(r,who,&q);
    assert(np_logon_ready(r,who.session) && !np_logon_bind(r,who,&q));
    struct ciuki_network_logon read={.operation=CIUKI_NETWORK_LOGON_READ,.length=1024};
    assert(!np_logon_control(r,who,&read) && read.length==5 && !memcmp(read.data,"dfs!!",5));
    assert(np_logon_control(r,stranger,&read)==-ENOENT);
    read.offset=6;assert(np_logon_control(r,who,&read)==-EINVAL);
    read.offset=0;read.length=1025;assert(np_logon_control(r,who,&read)==-EINVAL);
    /* Defaults belong to the session, not the explicitly mapped namespace. */
    struct np_mapping map={.letter='Z',.target="\\\\Fs1\\Root",.user="User",.domain="Domain"};
    memset(&server,0,sizeof(server));memset(&other,0,sizeof(other));strcpy(other.expected_user,"alice");other.deny_session=1;
    assert(!np_map(r,who,&map,"Password"));
    const char *remote[]={"\\Other\\data\\sub"};
    server.referral_len=referral(server.referral,2*13,"\\Fs1\\Root\\far",remote,1);
    struct np_credentials creds;
    fs_lock_take(&r->lock);assert(!np_target_credentials_locked(r,who,"\\\\Other\\data",&creds));fs_lock_drop(&r->lock);
    assert(!strcmp(creds.user,"alice") && !strcmp(creds.domain,"CORP") && !strcmp(creds.password,"UnifiedSecret"));
    memset(&creds,0,sizeof(creds));struct np_info info;
    assert(np_open(r,who,"Z:\\far\\file",O_RDONLY,&info)==-EACCES);
    q=query_logon(r,who,CIUKI_NETWORK_LOGON_PROMPT);assert(!strcmp(q.script,"\\\\Other\\data"));
    q=query_logon(r,who,CIUKI_NETWORK_LOGON_PROMPT);assert(!q.script[0]);
    /* Password-list consent supplies the target account after a refusal. */
    other.deny_session=0;strcpy(other.expected_user,"TargetUser");
    assert(!np_cache_set(r,who,"\\\\Other\\data",NP_CACHE_NETWORK,"TargetUser","TargetDomain","Different"));
    int h=np_open(r,who,"Z:\\far\\file",O_RDONLY,&info);assert(h>0 && !np_close(r,who,h));
    struct np_logon *l=logon_find(r,who);assert(l && !strcmp(l->password,"UnifiedSecret"));
    secret_record=l;script_record=l->data;free_observer=observe_erased;
    np_logoff(r,who);assert(erasures==2 && !secret_record && !script_record && !logon_find(r,who));
    free_observer=NULL;assert(np_logon_ready(r,who.session));
    /* Synchronous script delays activation, async above did not. */
    memset(&server,0,sizeof(server));strcpy(server.logon_script,"x.bat");r->logon_flags=9;
    q=prepare(r,2,"Pdc");bind_logon(r,who,&q);assert(!np_logon_ready(r,who.session));
    q=query_logon(r,who,CIUKI_NETWORK_LOGON_FINISH);assert(np_logon_ready(r,who.session) && !q.total);
    read=(struct ciuki_network_logon){.operation=CIUKI_NETWORK_LOGON_READ,.length=1};
    assert(!np_logon_control(r,who,&read) && !read.length);np_logoff(r,who);
    q=prepare(r,3,"Pdc");bind_logon(r,who,&q);assert(!np_logon_ready(r,who.session));
    test_clock+=180001;assert(np_logon_ready(r,who.session));np_logoff(r,who);
    /* Local fallback versus require-validation is observable and never a
     * validated result. Wrong credentials are not retried. */
    r->logon_flags=1;server.logon_status=2221;unsigned calls=server.logon_calls;
    q=prepare(r,4,"Pdc");assert(q.state==CIUKI_NETWORK_LOGON_PASSWORD && q.error==-EACCES && server.logon_calls==calls+1);
    bind_logon(r,who,&q);assert(!np_logon_allows_restore(r,who));l=logon_find(r,who);assert(l && !strcmp(l->password,"UnifiedSecret"));np_logoff(r,who);
    r->logon_flags=5;q=prepare(r,5,"Pdc");assert(np_logon_bind(r,who,&q)==-EACCES);
    q.operation=CIUKI_NETWORK_LOGON_CANCEL;assert(!np_logon_control(r,(struct np_identity){1000,0},&q));
    r->logon_flags=1;q=prepare(r,6,"");assert(q.state==CIUKI_NETWORK_LOGON_UNAVAILABLE && !q.total);bind_logon(r,who,&q);np_logoff(r,who);
    /* A successful password with an absent/unreadable/hostile assignment
     * remains validated, with a separate script error and no execution. */
    server.logon_status=0;strcpy(server.logon_script,"..\\evil.bat");
    q=prepare(r,7,"Pdc");assert(q.state==1 && q.error==-EACCES && !q.total);bind_logon(r,who,&q);np_logoff(r,who);
    strcpy(server.logon_script,"x.bat");server.script_size=65537;
    q=prepare(r,8,"Pdc");assert(q.state==1 && q.error==-EFBIG && !q.total);bind_logon(r,who,&q);np_logoff(r,who);
    server.script_size=0;server.open_status=0xc0000034;
    q=prepare(r,9,"Pdc");assert(q.state==1 && q.error==-ENOENT && !q.total);bind_logon(r,who,&q);np_logoff(r,who);
    server.open_status=0;server.read_zero=1;
    q=prepare(r,10,"Pdc");assert(q.state==1 && q.error==-EIO && !q.total);bind_logon(r,who,&q);np_logoff(r,who);
    server.read_zero=0;server.logon_script[0]=0;
    open_failures=1;q=prepare(r,11,"Pdc");assert(q.state==1 && !q.total && !open_failures);bind_logon(r,who,&q);np_logoff(r,who);
    open_failures=3;q=prepare(r,12,"Pdc");assert(q.state==3 && open_failures==1);open_failures=0;
    q.operation=CIUKI_NETWORK_LOGON_CANCEL;assert(!np_logon_control(r,(struct np_identity){1000,0},&q));
    q=prepare(r,13,"Pdc");test_clock+=30001;assert(np_logon_bind(r,who,&q)==-ETIMEDOUT);
    q=prepare(r,14,"Pdc");q=prepare(r,15,"Pdc");
    q.attempt_lo=14;assert(np_logon_bind(r,who,&q)==-ENOENT);q.attempt_lo=15;bind_logon(r,who,&q);
    np_logoff(r,who);
    q=(struct ciuki_network_logon){.uid=1000,.attempt_lo=16};strcpy(q.user,"alice");strcpy(q.controller,"Pdc");
    for(unsigned i=0;i<127;i++){q.password[2*i]=(char)0xc3;q.password[2*i+1]=(char)0xa9;}
    assert(!np_logon_prepare(r,&q));bind_logon(r,who,&q);
    fs_lock_take(&r->lock);assert(!np_target_credentials_locked(r,who,"\\\\Other\\data",&creds));fs_lock_drop(&r->lock);
    assert(strlen(creds.password)==254 && (unsigned char)creds.password[253]==0xa9);
    memset(&creds,0,sizeof(creds));np_logoff(r,who);
    const unsigned codes[]={5,2214,2217,2240,2241,2242,9999,2212};
    for(unsigned i=0;i<sizeof(codes)/sizeof(*codes);i++) {
        server.logon_code=codes[i];q=prepare(r,20+i,"Pdc");
        if(codes[i]==2212)assert(q.state==1 && q.error==-EIO && !q.total);
        else assert(q.state!=1 && q.error && !q.total);
        bind_logon(r,who,&q);np_logoff(r,who);
    }
    r->primary_logon=CIUKI_NETWORK_LOGON_WINDOWS;unsigned before_skip=server.logon_calls;
    q=prepare(r,40,"Pdc");assert(q.state==CIUKI_NETWORK_LOGON_NONE && server.logon_calls==before_skip);
    bind_logon(r,who,&q);assert(np_logon_allows_restore(r,who));np_logoff(r,who);
    /* fx-pointprint c23: the per-session key store (CIUKI_NETWORK_LOGON_KEY). */
    {
        uint8_t out[32];struct ciuki_network_logon k;
        #define KEY_Q(att,fill) (k=(struct ciuki_network_logon){.uid=1000,.attempt_lo=(att),.length=CIUKI_NETWORK_LOGON_KEY_BYTES,.operation=CIUKI_NETWORK_LOGON_KEY},memset(k.data,(fill),32),&k)
        q=prepare(r,60,"");
        assert(np_logon_key(r,KEY_Q(61,0x42))==-ENOENT && !k.data[0] && !k.data[31]);                 /* no record for that attempt; the caller's copy is wiped anyway */
        assert(np_logon_key(r,KEY_Q(60,0x42))==0 && !k.data[0] && !k.data[31]);                        /* stored, the caller's copy wiped */
        assert(np_logon_key(r,KEY_Q(60,0x43))==-EEXIST);                                              /* one key per logon: never replaced */
        k=(struct ciuki_network_logon){.uid=1000,.attempt_lo=60,.length=31,.operation=CIUKI_NETWORK_LOGON_KEY};assert(np_logon_key(r,&k)==-EINVAL);
        k=(struct ciuki_network_logon){.uid=1000,.attempt_lo=60,.length=32,.session=7,.operation=CIUKI_NETWORK_LOGON_KEY};assert(np_logon_key(r,&k)==-EINVAL);
        k=(struct ciuki_network_logon){.uid=0,.attempt_lo=60,.length=32,.operation=CIUKI_NETWORK_LOGON_KEY};assert(np_logon_key(r,&k)==-EINVAL);
        k=(struct ciuki_network_logon){.uid=1001,.attempt_lo=60,.length=32,.operation=CIUKI_NETWORK_LOGON_KEY};assert(np_logon_key(r,&k)==-ENOENT);   /* another user's attempt */
        assert(np_session_key(r,who,out)==-ENOENT);                                                   /* not bound to a session yet */
        bind_logon(r,who,&q);
        assert(!np_session_key(r,who,out));for(unsigned i=0;i<32;i++)assert(out[i]==0x42);
        fs_lock_take(&r->lock);memset(out,0,32);assert(!np_session_key_locked(r,who,out) && out[7]==0x42);fs_lock_drop(&r->lock);
        assert(np_session_key(r,stranger,out)==-ENOENT && np_session_key(r,(struct np_identity){1001,7},out)==-ENOENT && np_session_key(r,(struct np_identity){1000,0},out)==-ENOENT);
        assert(np_logon_key(r,KEY_Q(60,0x44))==-ENOENT);                                              /* a bound session's key cannot be swapped */
        { struct np_logon *l=logon_find(r,who);assert(l && l->has_key);memset(out,0,32);assert(!memcmp(l->key,(uint8_t[32]){[0 ... 31]=0x42},32)); }
        np_logoff(r,who);assert(np_session_key(r,who,out)==-ENOENT);                                   /* wiped with the record at logoff */
        /* CANCEL drops an unbound record with its key; a prepare of the same attempt starts without one */
        q=prepare(r,62,"");assert(!np_logon_key(r,KEY_Q(62,0x51)));
        k=(struct ciuki_network_logon){.operation=CIUKI_NETWORK_LOGON_CANCEL,.attempt_lo=62};assert(!np_logon_control(r,(struct np_identity){1000,0},&k));
        q=prepare(r,62,"");bind_logon(r,who,&q);assert(np_session_key(r,who,out)==-ENOENT);np_logoff(r,who);
        /* an unbound record that expires takes its key with it */
        q=prepare(r,63,"");assert(!np_logon_key(r,KEY_Q(63,0x52)));test_clock+=30001;np_logon_reap(r);
        assert(np_logon_key(r,KEY_Q(63,0x53))==-ENOENT);
        /* a session with no key (a logon that skipped it) simply has none */
        q=prepare(r,64,"");bind_logon(r,who,&q);assert(np_session_key(r,who,out)==-ENOENT);np_logoff(r,who);
        #undef KEY_Q
    }
    vfs_network_destroy(v);free(v);assert(!allocations && opened==closed);
    puts("PASS Round 2 domain logon: byte-level controller validation/download on same SMB uid, idempotence, retries/bounds, async/sync, local fallback/require, NETLOGON confinement/errors, unified defaults/DFS target refusal and consent, session isolation, cancellation, expiry and observed secret erasure");
    return 0;
}
