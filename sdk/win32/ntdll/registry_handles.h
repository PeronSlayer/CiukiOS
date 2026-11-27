/* Retain a bounded set of broker handles between read-only open/query/close
 * cycles. Each open returns a distinct process-local HKEY; closing it makes
 * that HKEY invalid immediately. No broker identity/ACL check is elided
 * across a publication stamp change. Included only by server.c under its
 * transport lock. SPDX-License-Identifier: LGPL-2.1-or-later */
#define REG_HANDLE_SLOTS 8u
#define REG_ALIAS_SLOTS 64u
#define REG_ALIAS_TAG 0xa0000000u /* broker identifiers are strictly below 0x80000000 */
static struct {
    uint32_t key,refs,epoch,bytes;
    uint8_t request[sizeof(struct w32r_request)+W32R_PATH+1];
    struct w32r_reply reply;
} registry_handles[REG_HANDLE_SLOTS];
static struct { uint32_t handle,slot; } registry_aliases[REG_ALIAS_SLOTS];
static uint32_t registry_alias_high;
_Alignas(4) static uint8_t registry_forward[W32R_MAX];
static void registry_handles_reset(void)
{ w32_fill(registry_handles,0,sizeof(registry_handles));w32_fill(registry_aliases,0,sizeof(registry_aliases)); }
static uint32_t registry_local_reply(void *out,uint32_t cap,uint32_t *used,uint32_t error)
{
    if(cap<sizeof(struct w32r_reply))return 13;
    struct w32r_reply r={.version=W32R_VERSION,.error=error};
    w32_copy(out,&r,sizeof(r));*used=sizeof(r);return 0;
}
static uint32_t registry_alias_reply(unsigned slot,unsigned alias,void *out,uint32_t cap,uint32_t *used)
{
    if(cap<sizeof(struct w32r_reply))return 13;
    uint32_t handle=REG_ALIAS_TAG|++registry_alias_high;
    registry_aliases[alias].handle=handle;registry_aliases[alias].slot=slot;
    registry_handles[slot].refs++;
    struct w32r_reply r=registry_handles[slot].reply;r.key=handle;
    w32_copy(out,&r,sizeof(r));*used=sizeof(r);return 0;
}
/* fx-hlperf: what the program asks of the registry, every 256 key requests
 * (answered here or by the broker): "[win32] load
 * check=registry-ops:256.create:C.open:O.query:Q.set:S.close:X.other:R.rpcs:B
 * module=ntdll.dll", rpcs the broker exchanges they needed. The trial's
 * registry-rpc record (registry_broker.h) counted only the exchanges, so it
 * could not say which calls a game made. */
static uint32_t registry_ops_seen,registry_ops_rpcs,registry_ops[6];
static void registry_ops_count(unsigned op,uint32_t exchanges_before)
{
    unsigned k=op==W32R_CREATE?0:op==W32R_OPEN?1:op==W32R_QUERY?2:op==W32R_SET?3:op==W32R_CLOSE?4:5;
    registry_ops[k]++;registry_ops_rpcs+=registry_exchanges-exchanges_before;
    if(++registry_ops_seen!=256)return;
    static const char *const names[6]={".create:",".open:",".query:",".set:",".close:",".other:"};
    char text[128];unsigned at=0;
    registry_digits(text,&at,"registry-ops:",256);
    for(unsigned i=0;i<6;i++)registry_digits(text,&at,names[i],registry_ops[i]);
    registry_digits(text,&at,".rpcs:",registry_ops_rpcs);text[at]=0;
    w32_diag("load","ntdll.dll",text);
    registry_ops_seen=registry_ops_rpcs=0;w32_fill(registry_ops,0,sizeof(registry_ops));
}
static uint32_t registry_handle_exchange_direct(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used);
static uint32_t registry_handle_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    uint32_t before=registry_exchanges;
    uint32_t e=registry_handle_exchange_direct(in,n,out,cap,used);
    registry_ops_count(((const struct w32r_request *)in)->op,before);
    return e;
}
static uint32_t registry_handle_exchange_direct(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    const struct w32r_request *q=in;
    /* fx-xf5: W32R_HIVE names keys by handle too (aliases are translated). */
    if(q->op>W32R_FLUSH&&q->op!=W32R_HIVE)return registry_cached_exchange(in,n,out,cap,used);
    int alias=-1;
    if((q->key&0xf0000000u)==REG_ALIAS_TAG) {
        for(unsigned i=0;i<REG_ALIAS_SLOTS;i++)if(registry_aliases[i].handle==q->key){alias=(int)i;break;}
        if(alias<0)return registry_local_reply(out,cap,used,6);
        unsigned slot=registry_aliases[alias].slot;
        if(q->op==W32R_CLOSE && q->version==1 && n==sizeof(*q)+2 &&
           q->path_bytes==1 && q->name_bytes==1 && !q->index && !q->type &&
           !q->access && !q->flags && !q->data_bytes &&
           !((const uint8_t *)in)[sizeof(*q)] && !((const uint8_t *)in)[sizeof(*q)+1]) {
            if(cap<sizeof(struct w32r_reply))return 13;
            registry_aliases[alias].handle=0;registry_handles[slot].refs--;
            return registry_local_reply(out,cap,used,0);
        }
        if(q->op==W32R_CLOSE)return registry_local_reply(out,cap,used,87);
        w32_copy(registry_forward,in,n);
        ((struct w32r_request *)registry_forward)->key=registry_handles[slot].key;
        in=registry_forward;q=in;
    }
    /* fx-hlperf: RegCreateKeyEx of a key that exists opens it (Microsoft
     * Learn, RegCreateKeyEx: "If the key already exists, the function opens
     * it", lpdwDisposition REG_OPENED_EXISTING_KEY). Half-Life's engine reads
     * every setting with RegCreateKeyEx/RegQueryValueEx/RegCloseKey (the
     * Quake-engine Sys_GetRegKeyValue pattern; hw.dll imports
     * RegCreateKeyExA): each call was three broker RPCs (trial upd12t: 4096
     * registry RPCs, about 5 s of the 19 s level load and 0.36 s inside the
     * launcher's first menu paint). A create the broker answered with
     * disposition 2 (opened, apps/w32srv/registry.c walk) is retained and
     * replayed like an open: same request bytes, same publication stamp, the
     * reply says opened again. A create that made the key is not retained. */
    int open=(q->op==W32R_OPEN || q->op==W32R_CREATE) && registry_key_readable(q->key) &&
        n<=sizeof(registry_handles[0].request) && cap>=sizeof(struct w32r_reply) &&
        registry_alias_high<0x0fffffffu;
    unsigned free_alias=REG_ALIAS_SLOTS;
    if(open)for(unsigned i=0;i<REG_ALIAS_SLOTS;i++)if(!registry_aliases[i].handle){free_alias=i;break;}
    if(free_alias==REG_ALIAS_SLOTS)open=0;
    uint32_t epoch=open ? registry_stamp() : 0;
    if(open && epoch)for(unsigned i=0;i<REG_HANDLE_SLOTS;i++) {
        if(registry_handles[i].key && registry_handles[i].epoch==epoch &&
           registry_handles[i].bytes==n && registry_bytes_equal(registry_handles[i].request,in,n))
            return registry_alias_reply(i,free_alias,out,cap,used);
    }
    unsigned slot=REG_HANDLE_SLOTS;
    if(open && epoch) {
        for(unsigned i=0;i<REG_HANDLE_SLOTS;i++)if(!registry_handles[i].key){slot=i;break;}
        if(slot==REG_HANDLE_SLOTS)for(unsigned i=0;i<REG_HANDLE_SLOTS;i++)if(!registry_handles[i].refs){slot=i;break;}
        if(slot<REG_HANDLE_SLOTS && registry_handles[slot].key) {
            /* Evict idle entries only. Live aliases continue naming the old
             * key after delete/recreate, as real open registry handles do. */
            struct { struct w32r_request q; char empty[2]; } close={.q={.version=1,.op=W32R_CLOSE,
                .key=registry_handles[slot].key,.path_bytes=1,.name_bytes=1}};
            struct w32r_reply reply;uint32_t bytes=0;
            uint32_t e=registry_cached_exchange(&close,sizeof(close.q)+2,&reply,sizeof(reply),&bytes);
            if(e)return e;
            registry_handles[slot].key=0;
        }
    }
    uint32_t e=registry_cached_exchange(in,n,out,cap,used);
    if(!e && open && epoch && slot<REG_HANDLE_SLOTS && *used==sizeof(struct w32r_reply) && registry_stamp()==epoch) {
        const struct w32r_reply *reply=out;
        /* fx-xf5: a key of a loaded hive (W32R_KEY_LOADED) is not retained:
         * an idle retained handle would keep RegUnLoadKey from unloading it. */
        if(reply->version==1 && !reply->error && reply->key && !(reply->key&0x80000000u) && reply->type!=W32R_KEY_LOADED &&
           (q->op!=W32R_CREATE || reply->disposition==2)) {
            registry_handles[slot].key=reply->key;registry_handles[slot].refs=0;
            registry_handles[slot].epoch=epoch;registry_handles[slot].bytes=n;
            registry_handles[slot].reply=*reply;w32_copy(registry_handles[slot].request,in,n);
            return registry_alias_reply(slot,free_alias,out,cap,used);
        }
    }
    return e;
}
