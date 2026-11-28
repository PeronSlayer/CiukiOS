/* fx-netgaps Round 2: private, session-owned unified network logon state.
 * Included once by network_provider.c. SPDX-License-Identifier: MIT */
struct np_logon {
    struct np_identity identity;
    uint64_t attempt;
    uint32_t expires, flags, state;
    int error, finished;
    char user[128], domain[128], password[512], script[260], prompt[260];
    unsigned char *data;
    unsigned bytes;
    /* fx-pointprint c23: the per-session key store. The key ACCOUNT derived from the logon password (CIUKI_NETWORK_LOGON_KEY), kept only here:
     * wiped with the record (logon_drop wipes the whole structure), never copied into a reply. */
    uint8_t key[CIUKI_NETWORK_LOGON_KEY_BYTES];
    bool has_key;
};
static bool np_logon_identity_locked(struct np_router *r,unsigned i,struct np_identity who)
{ return same(r->logons[i]->identity,who); }
static void logon_drop(struct np_router *r,unsigned i)
{
    struct np_logon *l=r->logons[i];
    __atomic_store_n(&r->logon_fence[i],0,__ATOMIC_RELEASE);
    if(l->data) { wipe(l->data,CIUKI_NETWORK_LOGON_SCRIPT_MAX);fs_contig_free(l->data,CIUKI_NETWORK_LOGON_SCRIPT_MAX); }
    wipe(l,sizeof(*l));fs_contig_free(l,sizeof(*l));r->logons[i]=0;
}
static struct np_logon *logon_find(struct np_router *r,struct np_identity who)
{
    for(unsigned i=0;i<NP_LOGONS;i++)if(r->logons[i] && same(r->logons[i]->identity,who))return r->logons[i];
    return 0;
}
static void logon_reply(const struct np_logon *l,struct ciuki_network_logon *q)
{
    q->flags=l->flags;q->state=l->state;q->error=l->error;q->total=l->bytes;
    memcpy(q->script,l->script,sizeof(q->script));
    wipe(q->password,sizeof(q->password));wipe(q->user,sizeof(q->user));
}
static void default_password(struct np_router *r,struct np_connection *c)
{
    struct np_logon *l=logon_find(r,c->identity);
    if(!l || !l->identity.session || !l->user[0])return;
    if(c->mapping.user[0] && (strcmp(c->mapping.user,l->user) || strcmp(c->mapping.domain,l->domain)))return;
    memcpy(c->mapping.user,l->user,sizeof(c->mapping.user));memcpy(c->mapping.domain,l->domain,sizeof(c->mapping.domain));
    memcpy(c->password,l->password,sizeof(c->password));
}
void np_auth_refused_locked(struct np_router *r,struct np_identity who,const char *target)
{
    struct np_logon *l=logon_find(r,who);unsigned n=root_length(target);
    if(l && n && n<sizeof(l->prompt) && !l->prompt[0]) {memcpy(l->prompt,target,n);l->prompt[n]=0;}
}
int np_logon_prepare(struct np_router *r,struct ciuki_network_logon *q)
{
    uint64_t attempt=(uint64_t)q->attempt_lo|((uint64_t)q->attempt_hi<<32);
    if(!q->uid || !attempt || !bounded(q->user,sizeof(q->user)) || !q->user[0] ||
       !bounded(q->password,sizeof(q->password)) || !bounded(q->controller,sizeof(q->controller)))return -EINVAL;
    /* fx-pointprint c24: the controller's answer is awaited WITHOUT the router lock (a dead domain controller no longer stalls every other network call).
     * r->logon_gate serializes the callers of this function (order: gate, then router; the gate is taken before the router lock and never while holding
     * it). Only this function fills an empty slot, so the slot chosen under the router lock is still free when the finished record is published; the
     * record is private to this thread until then. The second of two concurrent prepares of one uid and attempt waits at the gate and then takes the
     * idempotent path, so the controller is asked once. */
    fs_lock_take(&r->logon_gate);fs_lock_take(&r->lock);
    unsigned slot=NP_LOGONS;
    for(unsigned i=0;i<NP_LOGONS;i++) {
        struct np_logon *l=r->logons[i];
        if(l && !l->identity.session && (int32_t)(fs_now_ms()-l->expires)>=0)logon_drop(r,i);
        l=r->logons[i];
        if(l && !l->identity.session && l->identity.uid==q->uid && l->attempt==attempt) {
            logon_reply(l,q);fs_lock_drop(&r->lock);fs_lock_drop(&r->logon_gate);return 0; /* idempotent, no second validation */
        }
        if(l && !l->identity.session && l->identity.uid==q->uid) {logon_drop(r,i);l=0;}
        if(!l && slot==NP_LOGONS)slot=i;
    }
    int e=slot==NP_LOGONS ? -ENFILE : 0;
    struct np_logon *l=e ? 0 : fs_contig_alloc(sizeof(*l));if(!e && !l)e=-ENOMEM;
    int (*callback)(void *,const struct np_domain_logon *)=0;void *provider=0;bool validate=false,reachable=false;
    if(!e) {
        memset(l,0,sizeof(*l));l->identity.uid=q->uid;l->attempt=attempt;l->expires=fs_now_ms()+30000;
        l->flags=r->logon_flags;
        memcpy(l->user,q->user,sizeof(l->user));memcpy(l->password,q->password,sizeof(l->password));
        if(r->logon_flags&NP_LOGON_DOMAIN)memcpy(l->domain,r->logon_domain,16);
        validate=(r->installed&1) && r->primary_logon==NP_LOGON_CLIENT && (r->logon_flags&NP_LOGON_DOMAIN);
        reachable=r->installed==3 && r->bindings;
        for(unsigned i=0;validate && i<NP_PROVIDERS;i++)if(r->providers[i] && r->logon_callbacks[i]) {callback=r->logon_callbacks[i];provider=r->provider_context[i];break;}
    }
    fs_lock_drop(&r->lock);
    if(!e) {
        if(validate) {
            int result=-ENETUNREACH;unsigned privilege=0;
            l->data=fs_contig_alloc(CIUKI_NETWORK_LOGON_SCRIPT_MAX);
            if(!l->data)result=-ENOMEM;
            else if(q->controller[0] && reachable && callback) {
                struct np_domain_logon d={.server=q->controller,.user=l->user,.domain=l->domain,.password=l->password,
                    .workstation="CIUKIOS",.script=l->script,.script_bytes=sizeof(l->script),.privilege=&privilege,
                    .data=l->data,.capacity=CIUKI_NETWORK_LOGON_SCRIPT_MAX,.bytes=&l->bytes,.script_error=&l->error};
                for(unsigned tries=0;tries<2;tries++) {
                    result=callback(provider,&d);
                    if(!result || result==-EACCES || result==-EINVAL || result==-EPROTO)break;
                }
            }
            l->state=!result ? CIUKI_NETWORK_LOGON_VALIDATED : result==-EACCES ? CIUKI_NETWORK_LOGON_PASSWORD : CIUKI_NETWORK_LOGON_UNAVAILABLE;
            if(result) {l->error=result;l->script[0]=0;l->bytes=0;}
        }
        if(!l->bytes && l->data) {wipe(l->data,CIUKI_NETWORK_LOGON_SCRIPT_MAX);fs_contig_free(l->data,CIUKI_NETWORK_LOGON_SCRIPT_MAX);l->data=0;}
        l->finished=!l->bytes;
        fs_lock_take(&r->lock);r->logons[slot]=l;logon_reply(l,q);fs_lock_drop(&r->lock);
    }
    wipe(q->password,sizeof(q->password));fs_lock_drop(&r->logon_gate);return e;
}
int np_logon_bind(struct np_router *r,struct np_identity who,struct ciuki_network_logon *q)
{
    if(!who.session)return -EINVAL;
    uint64_t attempt=(uint64_t)q->attempt_lo|((uint64_t)q->attempt_hi<<32);
    fs_lock_take(&r->lock);int e=-ENOENT;
    for(unsigned i=0;i<NP_LOGONS;i++) {
        struct np_logon *l=r->logons[i];
        if(!l || l->identity.uid!=who.uid || l->attempt!=attempt || (l->identity.session && l->identity.session!=who.session))continue;
        if(!l->identity.session && (int32_t)(fs_now_ms()-l->expires)>=0) {logon_drop(r,i);e=-ETIMEDOUT;break;}
        if((l->flags&CIUKI_NETWORK_LOGON_REQUIRE) && l->state!=CIUKI_NETWORK_LOGON_VALIDATED) {e=-EACCES;break;}
        if(l->identity.session) {logon_reply(l,q);e=0;break;}
        l->identity=who;l->expires=fs_now_ms()+180000;
        if((l->flags&CIUKI_NETWORK_LOGON_SYNC) && !l->finished) {
            __atomic_store_n(&r->logon_deadline[i],l->expires,__ATOMIC_RELAXED);
            __atomic_store_n(&r->logon_fence[i],who.session,__ATOMIC_RELEASE);
        }
        logon_reply(l,q);e=0;break;
    }
    fs_lock_drop(&r->lock);return e;
}
int np_logon_control(struct np_router *r,struct np_identity who,struct ciuki_network_logon *q)
{
    fs_lock_take(&r->lock);struct np_logon *l=logon_find(r,who);
    if(q->operation==CIUKI_NETWORK_LOGON_CANCEL) {
        uint64_t attempt=(uint64_t)q->attempt_lo|((uint64_t)q->attempt_hi<<32);l=0;
        for(unsigned i=0;i<NP_LOGONS;i++)if(r->logons[i] && same(r->logons[i]->identity,who) && r->logons[i]->attempt==attempt){l=r->logons[i];break;}
    }
    int e=l ? 0 : -ENOENT;
    if(!e && q->operation==CIUKI_NETWORK_LOGON_CANCEL) {
        uint64_t attempt=(uint64_t)q->attempt_lo|((uint64_t)q->attempt_hi<<32);
        if(l->attempt!=attempt)e=-EACCES;
        else for(unsigned i=0;i<NP_LOGONS;i++)if(r->logons[i]==l){logon_drop(r,i);l=0;break;}
    } else if(!e && q->operation==CIUKI_NETWORK_LOGON_READ) {
        if(q->offset>l->bytes || !q->length || q->length>sizeof(q->data))e=-EINVAL;
        else {unsigned n=l->bytes-q->offset;if(n>q->length)n=q->length;if(n)memcpy(q->data,l->data+q->offset,n);q->length=n;}
    } else if(!e && q->operation==CIUKI_NETWORK_LOGON_FINISH) {
        l->finished=1;if(q->error)l->error=q->error;
        for(unsigned i=0;i<NP_LOGONS;i++)if(r->logons[i]==l)__atomic_store_n(&r->logon_fence[i],0,__ATOMIC_RELEASE);
        if(l->data){wipe(l->data,CIUKI_NETWORK_LOGON_SCRIPT_MAX);fs_contig_free(l->data,CIUKI_NETWORK_LOGON_SCRIPT_MAX);l->data=0;}
        l->bytes=0;
    } else if(!e && q->operation==CIUKI_NETWORK_LOGON_PROMPT) {
        memcpy(q->script,l->prompt,sizeof(q->script));l->prompt[0]=0;
        /* Don't overwrite the target with the NETLOGON script below. */
        l=0;
    } else if(!e && q->operation!=CIUKI_NETWORK_LOGON_QUERY)e=-EINVAL;
    if(l)logon_reply(l,q);
    wipe(q->password,sizeof(q->password));fs_lock_drop(&r->lock);return e;
}
/* CIUKI_NETWORK_LOGON_KEY: a record prepared for this uid and attempt takes the key (q->data[0..31], q->length 32). Before BIND only: once a session is bound
 * the key can no longer be replaced, so a later caller cannot swap the key under a running session. */
int np_logon_key(struct np_router *r,struct ciuki_network_logon *q)
{
    uint64_t attempt=(uint64_t)q->attempt_lo|((uint64_t)q->attempt_hi<<32);
    if(!q->uid || !attempt || q->session || q->length!=CIUKI_NETWORK_LOGON_KEY_BYTES)return -EINVAL;
    fs_lock_take(&r->lock);int e=-ENOENT;
    for(unsigned i=0;i<NP_LOGONS;i++) {
        struct np_logon *l=r->logons[i];
        if(!l || l->identity.session || l->identity.uid!=q->uid || l->attempt!=attempt)continue;
        if(l->has_key) {e=-EEXIST;break;}
        memcpy(l->key,q->data,CIUKI_NETWORK_LOGON_KEY_BYTES);l->has_key=true;e=0;break;
    }
    wipe(q->data,CIUKI_NETWORK_LOGON_KEY_BYTES);fs_lock_drop(&r->lock);return e;
}
/* CIUKI_NETWORK_LOGON_REKEY, router part (router lock held by the caller): every logon record of this uid whose key is the old one takes the new one, so a
 * live session keeps sealing its list under the key of the password it now has. Returns how many records changed. The comparison does not stop at the
 * first differing byte. */
unsigned np_logon_rekey_locked(struct np_router *r,uint32_t uid,const uint8_t old[CIUKI_NETWORK_LOGON_KEY_BYTES],const uint8_t next[CIUKI_NETWORK_LOGON_KEY_BYTES])
{
    unsigned changed=0;
    for(unsigned i=0;i<NP_LOGONS;i++) {
        struct np_logon *l=r->logons[i];
        if(!l || l->identity.uid!=uid || !l->has_key)continue;
        unsigned char diff=0;for(unsigned k=0;k<CIUKI_NETWORK_LOGON_KEY_BYTES;k++)diff|=(unsigned char)(l->key[k]^old[k]);
        if(diff)continue;
        memcpy(l->key,next,CIUKI_NETWORK_LOGON_KEY_BYTES);changed++;
    }
    return changed;
}
/* The key of a bound session for the kernel's password list: -ENOENT without a logon record or key (a remote or restored session without a logon through
 * ACCOUNT, safe mode): the list then lives in memory for the session only. The _locked form is for callbacks that run under the router lock. */
int np_session_key_locked(struct np_router *r,struct np_identity who,uint8_t out[CIUKI_NETWORK_LOGON_KEY_BYTES])
{
    if(!who.session)return -ENOENT;
    struct np_logon *l=logon_find(r,who);
    if(!l || !l->has_key)return -ENOENT;
    memcpy(out,l->key,CIUKI_NETWORK_LOGON_KEY_BYTES);return 0;
}
int np_session_key(struct np_router *r,struct np_identity who,uint8_t out[CIUKI_NETWORK_LOGON_KEY_BYTES])
{ fs_lock_take(&r->lock);int e=np_session_key_locked(r,who,out);fs_lock_drop(&r->lock);return e; }
bool np_logon_ready(struct np_router *r,uint32_t session)
{
    /* No router lock or private-record pointer in the security path. */
    for(unsigned i=0;i<NP_LOGONS;i++)
        if(__atomic_load_n(&r->logon_fence[i],__ATOMIC_ACQUIRE)==session &&
           (int32_t)(fs_now_ms()-__atomic_load_n(&r->logon_deadline[i],__ATOMIC_RELAXED))<0)return false;
    return true;
}

bool np_logon_allows_restore(struct np_router *r,struct np_identity who)
{
    fs_lock_take(&r->lock);struct np_logon *l=logon_find(r,who);
    bool yes=!l || l->state==CIUKI_NETWORK_LOGON_NONE || l->state==CIUKI_NETWORK_LOGON_VALIDATED;
    fs_lock_drop(&r->lock);return yes;
}

void np_logon_reap(struct np_router *r)
{
    if(!fs_lock_try_take(&r->lock))return;
    for(unsigned i=0;i<NP_LOGONS;i++) {
        struct np_logon *l=r->logons[i];
        if(!l || (int32_t)(fs_now_ms()-l->expires)<0)continue;
        if(!l->identity.session)logon_drop(r,i);
        else if(!l->finished) {
            l->finished=1;l->error=-ETIMEDOUT;
            __atomic_store_n(&r->logon_fence[i],0,__ATOMIC_RELEASE);
            if(l->data){wipe(l->data,CIUKI_NETWORK_LOGON_SCRIPT_MAX);fs_contig_free(l->data,CIUKI_NETWORK_LOGON_SCRIPT_MAX);l->data=0;}
            l->bytes=0;
        }
    }
    fs_lock_drop(&r->lock);
}
