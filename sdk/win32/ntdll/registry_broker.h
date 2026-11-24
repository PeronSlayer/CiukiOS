/* Direct retained REGISTRY link. Included by server.c, no external symbols.
 * Private transport, not a public Win32 header. SPDX-License-Identifier: MIT */
#include "../../private/registry_protocol.h"
static uint32_t registry_fd=UINT32_MAX,registry_generation,registry_peer;
static uint64_t registry_serial;
/* Logical RPCs, excluding CSC1 message fragmentation and RB_MACHINE_ID.
 * FastPebLock serializes the counters with each complete registry call.
 * fx-gamesquit: the T23 trial upd12n showed hl.exe blocked on the REGISTRY
 * link for about 6 s before its launcher window, and this summary never
 * reached the log: the kernel accepts only the loader's diagnostic events
 * (src/kernel/proc/win32/diagnostics.c), and '=' or ',' is no token there.
 * It now goes out as a load record every 256 calls with the calls' own wait:
 * "[win32] load check=registry-rpc:256.rpcs:N.wait_ms:W.max_ms:M
 * module=ntdll.dll pid= tid=" (the broker's link-cost record names the
 * service's own time for the same link). */
static uint32_t registry_calls,registry_rpcs,registry_wait_ms,registry_max_ms;
static uint32_t registry_exchanges; /* fx-hlperf: broker exchanges ever made (registry_handles.h ops record) */
static void registry_digits(char *text,unsigned *at,const char *label,uint32_t value)
{
    char digits[10];unsigned n=0;
    while(*label)text[(*at)++]=*label++;
    do{digits[n++]=(char)('0'+value%10);value/=10;}while(value);
    while(n)text[(*at)++]=digits[--n];
}
static uint64_t registry_now_ms(void)
{
    struct ciuki_timespec t;w32_fill(&t,0,sizeof(t));
    if((int32_t)w32r_gate(CIUKI_SYS_CLOCK_GETTIME,CLOCK_MONOTONIC,(uintptr_t)&t,0)<0)return 0;
    return (uint64_t)t.tv_sec*1000u+(uint64_t)(uint32_t)t.tv_nsec/1000000u;
}
static void broker_stats(uint64_t started)
{
    uint64_t now=started?registry_now_ms():0;uint32_t spent=started&&now>=started?(uint32_t)(now-started):0;
    registry_wait_ms+=spent;if(spent>registry_max_ms)registry_max_ms=spent;registry_exchanges++;
    if(++registry_calls!=256)return;
    char text[96];unsigned at=0;
    registry_digits(text,&at,"registry-rpc:",256);registry_digits(text,&at,".rpcs:",registry_rpcs);
    registry_digits(text,&at,".wait_ms:",registry_wait_ms);registry_digits(text,&at,".max_ms:",registry_max_ms);text[at]=0;
    w32_diag("load","ntdll.dll",text);registry_calls=registry_rpcs=registry_wait_ms=registry_max_ms=0;
}
static uint32_t br32(const void *v){const uint8_t *p=v;return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint64_t br64(const void *v){const uint8_t *p=v;return br32(p)|(uint64_t)br32(p+4)<<32;}
static void bw32(void *v,uint32_t n){uint8_t *p=v;for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(i*8));}
static void bw64(void *v,uint64_t n){bw32(v,(uint32_t)n);bw32((uint8_t *)v+4,(uint32_t)(n>>32));}
static uint32_t broker_errno(int32_t e){return e==-13||e==-1?5:e==-11?170:e==-12?8:e==-22?87:e==-95?120:e==-5?1016:1062;}
static void registry_cache_reset(void);
static void broker_close(void){registry_cache_reset();if(registry_fd!=UINT32_MAX)w32r_gate(CIUKI_SYS_CLOSE,registry_fd,0,0);registry_fd=UINT32_MAX;registry_generation=registry_peer=0;}
/* The process's one REGISTRY link, connected on first use. */
static uint32_t broker_connect(void)
{
    if(registry_fd!=UINT32_MAX)return 0;
    struct ciuki_security_link q={.version=1,.size=64,.service=4},r={0};
    struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_CONNECT,
        .spawn_address=(uint32_t)(uintptr_t)&q,.output_address=(uint32_t)(uintptr_t)&r,.output_bytes=64};
#ifdef W32_HOST_MODEL
    extern int32_t w32r_host_security(struct ciuki_security_args *,const struct ciuki_security_link *,struct ciuki_security_link *) __attribute__((weak));
    int32_t e=w32r_host_security?w32r_host_security(&a,&q,&r):-38;
#else
    int32_t e=(int32_t)w32r_gate(CIUKI_SYS_SECURITY,(uintptr_t)&a,64,0);
#endif
    if(e<0)return broker_errno(e);
    if(r.endpoint_fd<0||r.server_role!=CIUKI_SECURITY_ROLE_REGISTRY||!r.endpoint_generation){
        if(r.endpoint_fd>=0)w32r_gate(CIUKI_SYS_CLOSE,(uint32_t)r.endpoint_fd,0,0);return 1062;}
    registry_fd=(uint32_t)r.endpoint_fd;registry_generation=r.endpoint_generation;registry_peer=r.peer_pid;registry_serial=0;
    return 0;
}
/* fx-xf5 round 3: puts Win32 file handle `file` (0: none) in slot `slot` of
 * the REGISTRY link for the next request (call 101
 * CIUKI_SECURITY_SERVICE_FILE GIVE); the broker takes it while serving it. */
static uint32_t broker_give(unsigned slot,uint32_t file)
{
    struct ciuki_security_file q={.version=CIUKI_SECURITY_FILE_VERSION,.size=sizeof(q),.action=CIUKI_SECURITY_FILE_GIVE,
        .flags=file?CIUKI_SECURITY_FILE_WIN32:0,.endpoint_fd=(int32_t)registry_fd,.slot=slot,.file=file?file:CIUKI_SECURITY_FILE_NONE},r;
    w32_fill(&r,0,sizeof(r));
    struct ciuki_security_args a={.version=1,.size=64,.operation=CIUKI_SECURITY_SERVICE_FILE,
        .spawn_address=(uint32_t)(uintptr_t)&q,.output_address=(uint32_t)(uintptr_t)&r,.output_bytes=sizeof(r)};
#ifdef W32_HOST_MODEL
    extern int32_t w32r_host_file(struct ciuki_security_args *,const struct ciuki_security_file *,struct ciuki_security_file *) __attribute__((weak));
    int32_t e=w32r_host_file?w32r_host_file(&a,&q,&r):-38;
#else
    int32_t e=(int32_t)w32r_gate(CIUKI_SYS_SECURITY,(uintptr_t)&a,64,0);
#endif
    /* EBADF: not a file handle of this process (6); EINVAL: not a local
     * regular file (87); a broken link is the transport's (1062). */
    return !e?0:e==-9?6:e==-22?87:e==-13||e==-3?1062:broker_errno(e);
}
static uint32_t broker_rpc(unsigned op,const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    *used=0;if(n>RB_BODY_MAX)return 87;
    uint32_t c=broker_connect();if(c)return c;
    uint64_t id=++registry_serial;if(!id){broker_close();return 1062;}
    if(op>=RB_WIN32&&op<=RB_WIN32_READ)registry_rpcs++;
    uint32_t at=0;
    do{
        struct ciuki_message m;w32_fill(&m,0,sizeof(m));uint8_t *h=m.data;uint32_t take=n-at;if(take>192)take=192;
        bw32(h,0x31435343);bw32(h+4,1);bw32(h+8,64);bw32(h+12,4);bw32(h+16,op);bw32(h+20,1);bw64(h+24,id);
        bw32(h+32,registry_generation);bw32(h+36,take);bw32(h+52,n);bw32(h+56,at);
        if(take)w32_copy(h+64,(const uint8_t *)in+at,take);m.length=64+take;
        int32_t e=(int32_t)w32r_gate(CIUKI_SYS_CHANNEL_SEND,registry_fd,(uintptr_t)&m,0);
        if(e<0){broker_close();return broker_errno(e);}at+=take;
    }while(at<n);
    at=0;uint32_t total=0;
    do{
        struct ciuki_message m;w32_fill(&m,0,sizeof(m));
        int32_t e=(int32_t)w32r_gate(CIUKI_SYS_CHANNEL_RECV,registry_fd,(uintptr_t)&m,0);
        if(e!=1){broker_close();return e<0?broker_errno(e):1062;}
        if(m.fd_count){for(unsigned i=0;i<m.fd_count;i++)w32r_gate(CIUKI_SYS_CLOSE,(uint32_t)m.fds[i],0,0);broker_close();return 13;}
        const uint8_t *h=m.data;uint32_t take=br32(h+36),length=br32(h+52);
        if(m.sender_pid!=registry_peer||m.length<64||br32(h)!=0x31435343||br32(h+4)!=1||br32(h+8)!=64||br32(h+12)!=4||
           br32(h+16)!=op||br32(h+20)!=2||br64(h+24)!=id||br32(h+32)!=registry_generation||take>192||
           m.length!=64+take||length>RB_BODY_MAX||length>cap||br32(h+56)!=at||br32(h+60)){
            broker_close();return 13;
        }
        int32_t status=(int32_t)br32(h+48);if(status){if(status>=0||length||take||at){broker_close();return 13;}return broker_errno(status);}
        if(!at)total=length;else if(total!=length){broker_close();return 13;}
        if(take>total-at||(!take&&total)){broker_close();return 13;}
        if(take)w32_copy((uint8_t *)out+at,h+64,take);at+=take;
    }while(at<total);
    *used=at;return 0;
}
static void broker_header(uint8_t *p,uint32_t offset,uint32_t total){w32_fill(p,0,32);bw32(p,1);bw32(p+8,offset);bw32(p+12,total);}
static uint32_t broker_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    void *heap=NtCurrentTeb()->ProcessEnvironmentBlock->ProcessHeap;
    uint64_t started=registry_now_ms();
    uint8_t *body=RtlAllocateHeap(heap,0,RB_BODY_MAX);if(!body)return 8;uint8_t reply[32];uint32_t bytes=0;
    uint32_t e=0;
    if(n<=RB_BODY_MAX){
        e=broker_rpc(RB_WIN32,in,n,body,RB_BODY_MAX,&bytes);
        if(e)goto done; /* An executed mutation must never be replayed. */
        if(bytes!=32){
            if(bytes<sizeof(struct w32r_reply)||bytes>cap){e=13;goto done;}
            w32_copy(out,body,bytes);*used=bytes;goto done;
        }
        w32_copy(reply,body,32);
        if(br32(reply+12)<=RB_BODY_MAX){e=13;goto done;}
    }else{
        broker_header(body,0,n);e=broker_rpc(RB_WIN32_BEGIN,body,32,reply,32,&bytes);
        for(uint32_t at=0;!e&&at<n;){uint32_t take=n-at;if(take>RB_PAGE)take=RB_PAGE;
            broker_header(body,at,n);w32_copy(body+32,(const uint8_t *)in+at,take);
            e=broker_rpc(RB_WIN32_PART,body,32+take,reply,32,&bytes);at+=take;
        }
        if(!e){broker_header(body,0,n);e=broker_rpc(RB_WIN32_COMMIT,body,32,reply,32,&bytes);}
    }
    uint32_t total=!e&&bytes==32?br32(reply+12):0;
    if(!e&&(bytes!=32||br32(reply)!=1||br32(reply+4)||br32(reply+8)||br64(reply+16)||br64(reply+24)||
            total<sizeof(struct w32r_reply)||total>W32R_MAX||total>cap))e=13;
    for(uint32_t at=0;!e&&at<total;){uint32_t take=total-at;if(take>RB_PAGE)take=RB_PAGE;
        broker_header(reply,at,total);e=broker_rpc(RB_WIN32_READ,reply,32,body,RB_BODY_MAX,&bytes);
        if(!e&&(bytes!=32+take||br32(body)!=1||br32(body+4)||br32(body+8)!=at||br32(body+12)!=total||br64(body+16)||br64(body+24)))e=13;
        if(!e)w32_copy((uint8_t *)out+at,body+32,take);at+=take;
    }
    if(!e)*used=total;
done:
    if(e)broker_close();RtlFreeHeap(heap,0,body);broker_stats(started);return e;
}
