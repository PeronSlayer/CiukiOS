/* Process-local read cache; included only by server.c under FastPebLock.
 * No TTL: a protected publication stamp and the live endpoint fence reads.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define REG_CACHE_SLOTS 32u
#define REG_CACHE_DATA 4096u
struct registry_read {
    uint32_t input_bytes, output_bytes;
    uint8_t input[sizeof(struct w32r_request)+W32R_NAME+1];
    uint8_t output[sizeof(struct w32r_reply)+REG_CACHE_DATA];
};
static struct registry_read *registry_reads;
static uint32_t registry_read_epoch, registry_read_next;
static uint32_t registry_read_queries, registry_read_hits;
static int registry_bytes_equal(const uint8_t *a,const uint8_t *b,uint32_t n)
{ for(uint32_t i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1; }
static void registry_read_stats(int hit)
{
    registry_read_hits+=!!hit;
    if(++registry_read_queries!=256)return;
    char line[40]="queries=256,hits=",digits[10];unsigned at=16,n=0,value=registry_read_hits;
    do{digits[n++]=(char)('0'+value%10);value/=10;}while(value);
    while(n)line[at++]=digits[--n];line[at]=0;
    w32_diag("registry-cache","ntdll.dll",line);
    registry_read_queries=registry_read_hits=0;
}
static struct { uint32_t key, readable; } registry_keys[256];
static int registry_key_readable(uint32_t key)
{
    if(key==W32R_HKCR || key==W32R_HKCU || key==W32R_HKLM || key==W32R_HKU || key==W32R_HKCC)return 1;
    for(unsigned i=0;i<256;i++)if(registry_keys[i].key==key)return registry_keys[i].readable;
    return 0; /* HKDD, dynamic descendants and untracked handles bypass. */
}
static void registry_cache_clear(void)
{
    if(registry_reads)for(unsigned i=0;i<REG_CACHE_SLOTS;i++)registry_reads[i].input_bytes=0;
    registry_read_epoch=registry_read_next=0;
}
static void registry_cache_reset(void)
{
    registry_handles_reset();
    registry_cache_clear();w32_fill(registry_keys,0,sizeof(registry_keys));
    if(registry_reads)RtlFreeHeap(NtCurrentTeb()->ProcessEnvironmentBlock->ProcessHeap,0,registry_reads);
    registry_reads=NULL;
}
static uint32_t registry_stamp(void)
{
    if(registry_fd==UINT32_MAX)return 0;
#ifdef W32_HOST_MODEL
    extern uint32_t w32r_host_cache_query(uint32_t,uint32_t) __attribute__((weak));
    return w32r_host_cache_query ? w32r_host_cache_query(registry_fd,registry_generation) : 0;
#else
    struct ciuki_security_args a={.version=1,.size=64,
        .operation=CIUKI_SECURITY_REGISTRY_CACHE_QUERY,.endpoint_fd=(int32_t)registry_fd};
    if((int32_t)w32r_gate(CIUKI_SYS_SECURITY,(uintptr_t)&a,sizeof(a),0)<0 || a.state!=registry_generation)return 0;
    return a.result;
#endif
}
static uint32_t registry_cached_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    const struct w32r_request *q=in;
    int query=q->op==W32R_QUERY && registry_key_readable(q->key) &&
        q->path_bytes==1 && q->name_bytes && q->name_bytes<=W32R_NAME && !q->data_bytes &&
        n==sizeof(*q)+1+q->name_bytes;
    uint32_t stamp=query ? registry_stamp() : 0;
    if(!stamp || stamp!=registry_read_epoch)registry_cache_clear();
    if(query && stamp && registry_reads)for(unsigned i=0;i<REG_CACHE_SLOTS;i++) {
        struct registry_read *r=registry_reads+i;
        if(r->input_bytes==n && registry_bytes_equal(r->input,in,n) && r->output_bytes<=cap) {
            w32_copy(out,r->output,r->output_bytes);*used=r->output_bytes;registry_read_stats(1);return 0;
        }
    }
    if(q->op==W32R_QUERY)registry_read_stats(0);
    if(q->op!=W32R_OPEN && q->op!=W32R_QUERY && q->op!=W32R_INFO &&
       q->op!=W32R_ENUM_KEY && q->op!=W32R_ENUM_VALUE)registry_cache_clear();
    uint32_t e=broker_exchange(in,n,out,cap,used);
    if(e || *used<sizeof(struct w32r_reply))return e;
    const struct w32r_reply *reply=out;
    if(reply->version!=W32R_VERSION)return e;
    if(q->op==W32R_CLOSE && !reply->error) {
        for(unsigned i=0;i<256;i++)if(registry_keys[i].key==q->key)registry_keys[i].key=0;
    }
    if((q->op==W32R_OPEN || q->op==W32R_CREATE) && !reply->error && reply->key) {
        int readable=registry_key_readable(q->key);
        for(unsigned i=0;i<256;i++)if(!registry_keys[i].key || registry_keys[i].key==reply->key) {
            registry_keys[i].key=reply->key;registry_keys[i].readable=readable;break;
        }
    }
    if(query && stamp && (reply->error==0 || reply->error==2) && !reply->name_bytes &&
       reply->data_bytes<=REG_CACHE_DATA && *used==sizeof(*reply)+reply->data_bytes &&
       registry_stamp()==stamp) {
        if(!registry_reads) {
            registry_reads=RtlAllocateHeap(NtCurrentTeb()->ProcessEnvironmentBlock->ProcessHeap,0,
                                         REG_CACHE_SLOTS*sizeof(*registry_reads));
            if(!registry_reads)return 0; /* Successful reads survive cache OOM. */
            w32_fill(registry_reads,0,REG_CACHE_SLOTS*sizeof(*registry_reads));
        }
        registry_read_epoch=stamp;
        struct registry_read *r=registry_reads+(registry_read_next++%REG_CACHE_SLOTS);
        r->input_bytes=n;r->output_bytes=*used;
        w32_copy(r->input,in,n);w32_copy(r->output,out,*used);
    }
    return 0;
}
