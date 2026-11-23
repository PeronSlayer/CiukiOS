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
static uint32_t registry_handle_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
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
    int open=q->op==W32R_OPEN && registry_key_readable(q->key) &&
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
        if(reply->version==1 && !reply->error && reply->key && !(reply->key&0x80000000u) && reply->type!=W32R_KEY_LOADED) {
            registry_handles[slot].key=reply->key;registry_handles[slot].refs=0;
            registry_handles[slot].epoch=epoch;registry_handles[slot].bytes=n;
            registry_handles[slot].reply=*reply;w32_copy(registry_handles[slot].request,in,n);
            return registry_alias_reply(slot,free_alias,out,cap,used);
        }
    }
    return e;
}
