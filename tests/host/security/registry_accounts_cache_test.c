/* fx-sessionr2: the registry's account reader (apps/registry/accounts.c)
 * with a scripted ACCOUNTS service. machine.sid is verified once for the
 * service's life (a failed read is retried); the profile (op 8) is asked
 * again only when op 1 reports a new account generation; op 1 itself runs
 * on every check. fx-gamesquit round 2: the broker checks when a link opens
 * (and at its two administrative commit points), no longer per request
 * (tests/host/security/win32_broker_test.c token_cases).
 * Build (test_registry_cache.py): clang -std=c17 -D_GNU_SOURCE -Wno-macro-redefined -I src/kernel/include
 *        -I apps/registry ... tests/host/security/registry_accounts_cache_test.c
 *        src/kernel/lib/sha256.c
 * SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/sha256.h>

FILE *test_fopen(const char *, const char *);
#define fopen test_fopen /* the storage boundary, as runtime_protocol_test.c */
#include "../../../apps/registry/accounts.c"

uint32_t rb_get32(const void *v){const uint8_t *p=v;return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
uint64_t rb_get64(const void *v){const uint8_t *p=v;return rb_get32(p)|(uint64_t)rb_get32(p+4)<<32;}
void rb_put32(void *v,uint32_t x){uint8_t *p=v;for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(x>>(8*i));}
void rb_put64(void *v,uint64_t x){rb_put32(v,(uint32_t)x);rb_put32((uint8_t *)v+4,(uint32_t)(x>>32));}
struct rt *reg_tree_new(const char *n){(void)n;return NULL;}
int reg_put(struct rt *t,const char *k,const char *n,enum reg_type y,const void *d,size_t s){(void)t;(void)k;(void)n;(void)y;(void)d;(void)s;return -1;}
char *reg_serialise(struct rt *t,const char *k,size_t *n){(void)t;(void)k;(void)n;return NULL;}
void reg_tree_free(struct rt *t){(void)t;}
void reg_remote_close(struct reg_remote *r){r->fd=-1;}

/* ---- the scripted ACCOUNTS service ---- */
static uint64_t generation=7;
static uint32_t flags=1, groups=2;
static unsigned op1_calls, op8_calls, sid_opens;
static int sid_missing;
static uint8_t sid_file[64];
FILE *test_fopen(const char *path,const char *mode)
{
    assert(!strcmp(path,"/System/Security/machine.sid")&&!strcmp(mode,"rb"));
    sid_opens++;
    if(sid_missing){errno=ENOENT;return NULL;}
    return fmemopen(sid_file,64,"rb");
}
int reg_registry_rpc(struct reg_remote *r,unsigned op,const void *req,size_t n,void *out,size_t cap,size_t *used)
{
    const uint8_t *q=req;uint8_t *a=out;assert(n==312&&cap==272);r->fd=3;
    uint32_t uid=rb_get32(q+36);memset(a,0,cap);
    if(op==1){
        op1_calls++;rb_put32(a,1);rb_put32(a+4,1);rb_put64(a+8,generation);rb_put32(a+16,uid);
        rb_put32(a+20,groups);rb_put32(a+24,flags);snprintf((char *)a+32,32,"user%u",uid);*used=160;return 0;
    }
    assert(op==8);op8_calls++;
    assert(rb_get64(q+40)==generation);   /* the profile asked is the current generation's */
    rb_put32(a,1);rb_put32(a+4,272);rb_put32(a+8,uid);rb_put64(a+16,generation);
    snprintf((char *)a+32,64,"C:\\\\USERS\\\\U%u-G%llu",uid,(unsigned long long)generation);*used=272;return 0;
}

int main(void)
{
    memcpy(sid_file,"CIUKISID",8);for(unsigned i=0;i<3;i++)rb_put32(sid_file+8+i*4,0x1000+i);
    rb_put64(sid_file+24,0xABCDEF);sha256(sid_file,32,sid_file+32);
    struct rb_identity id;int enabled=0;

    /* machine.sid missing (before first boot finished): not cached. */
    sid_missing=1;
    assert(rb_installation_identity(&id)==-ENOENT && sid_opens==1);
    assert(rb_account_current(NULL,0,&id,&enabled)==-ENOENT && sid_opens==2);
    sid_missing=0;
    assert(!rb_account_current(NULL,0,&id,&enabled) && enabled && id.volume==0xABCDEF && id.machine_sid[2]==0x1002);
    for(unsigned i=0;i<100;i++)assert(!rb_account_current(NULL,0,&id,&enabled));
    assert(!rb_installation_identity(&id) && id.machine_sid[0]==0x1000 && sid_opens==3);
    puts("PASS registry cache: machine.sid verified once for the service's life, a failed read is retried");

    /* 200 requests of uid 1000: 200 account checks, one profile. */
    for(unsigned i=0;i<200;i++){
        assert(!rb_account_current(NULL,1000,&id,&enabled) && enabled && id.uid==1000 && id.account_generation==7);
        assert(!strcmp(id.profile,"C:\\\\USERS\\\\U1000-G7") && id.volume==0xABCDEF);
    }
    assert(op1_calls==200 && op8_calls==1 && sid_opens==3);
    /* A second user keeps its own profile. */
    assert(!rb_account_current(NULL,1001,&id,&enabled) && !strcmp(id.profile,"C:\\\\USERS\\\\U1001-G7") && op8_calls==2);
    assert(!rb_account_current(NULL,1000,&id,&enabled) && !strcmp(id.profile,"C:\\\\USERS\\\\U1000-G7") && op8_calls==2);
    puts("PASS registry cache: one ACCOUNTS round trip per request; the profile per (uid, generation)");

    /* The account changes (password, groups, profile move): new generation,
     * the profile is asked again at the very next check. */
    generation=8;groups=1;
    assert(!rb_account_current(NULL,1000,&id,&enabled) && id.account_generation==8 && op8_calls==3);
    assert(!strcmp(id.profile,"C:\\\\USERS\\\\U1000-G8") && id.group_count==1 && id.groups[0]==544);
    /* Disabled: refused by the caller (kernel_adapter inspect) at once. */
    flags=0;unsigned before=op1_calls;
    assert(!rb_account_current(NULL,1000,&id,&enabled) && !enabled && op1_calls==before+1);
    flags=1;
    /* The link closes: every cached profile is dropped with it. */
    rb_account_close();
    assert(!rb_account_current(NULL,1000,&id,&enabled) && op8_calls==4);
    struct rb_account_stats st;rb_account_stats(&st);
    assert(st.profile_calls==4 && st.machine_reads==3 && st.calls==op1_calls+op8_calls);
    puts("PASS registry cache: a new generation refetches the profile, a disabled account applies at once, close drops the cache");
    return 0;
}
