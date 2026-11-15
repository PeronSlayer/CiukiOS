/* Production private readers against independent Python wire fixtures.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include "../../../apps/accounts/native_layout.h"
#include "../../../src/kernel/fs/owner.h"
#include "../../../src/kernel/fs/security_policy.h"
#include <ciuki/security.h>
#include <ciuki/sha256.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct security_subject { struct ciuki_credential credential; bool live; };
void native_views_tests(void);
bool security_subject_live(const struct security_subject *s) { return s && s->live; }
const struct ciuki_credential *security_subject_credential(const struct security_subject *s) { return &s->credential; }
static bool fail_alloc;
static void *allocate(void *ctx,size_t n) { (void)ctx; return fail_alloc?0:calloc(1,n); }
static void deallocate(void *ctx,void *p,size_t n) { (void)ctx; (void)n; free(p); }
static struct nl_blob load(const char *dir,const char *name)
{
    char path[1024]; assert(snprintf(path,sizeof(path),"%s/%s",dir,name)>0);
    FILE *f=fopen(path,"rb"); assert(f); assert(!fseek(f,0,SEEK_END)); long n=ftell(f); assert(n>=0);
    rewind(f); uint8_t *p=malloc((size_t)n+1); assert(p);
    assert(fread(p,1,(size_t)n,f)==(size_t)n); assert(!fclose(f)); return (struct nl_blob){p,(size_t)n};
}
static int record(int kind,const char *dir)
{
    struct nl_blob b=load(dir,"input"); struct nl_record r;
    const struct nl_identity id={0,77,42,10};
    int e=nl_record_read((enum nl_kind)kind,b.data,b.bytes,&id,&r);
    if(!e) {
        uint8_t *copy=malloc(b.bytes); assert(copy); size_t used=0;
        if(kind==NL_ALLOCATION) {
            struct nl_allocation a; assert(!nl_allocation_read(&r,&a));
            assert(!nl_allocation_encode(&a,copy,b.bytes,&used));
        } else assert(!nl_record_build((enum nl_kind)kind,&r.identity,b.data+64,nl_u32(b.data+52),copy,b.bytes,&used));
        assert(used==b.bytes && !memcmp(copy,b.data,used));
        for(size_t i=0;i<b.bytes;i++) {
            copy[i]^=1; struct nl_record bad;
            assert(nl_record_read((enum nl_kind)kind,copy,b.bytes,&id,&bad)); copy[i]^=1;
            assert(nl_record_read((enum nl_kind)kind,b.data,i,&id,&bad));
        }
        free(copy);
    }
    free((void *)b.data); printf("record=%d\n",e); return e?1:0;
}
static int bundle(unsigned layout,const char *dir)
{
    static const char *const names[]={"ACCOUNT","OWNER","ALIASES","FOLDERS","POLICY","PROJ"};
    struct nl_blob blobs[NL_BLOBS]; for(unsigned i=0;i<NL_BLOBS;i++) blobs[i]=load(dir,names[i]);
    struct nl_blob wire=load(dir,"BUNDLE"); struct nl_generation g={0};
    struct acct_store store={.kernel={.allocate=allocate,.deallocate=deallocate}};
    const struct nl_identity id={0,77,42,10};
    int e=acct_layout_generation(&store,layout,wire,blobs,&id,&g);
    if(!e) {
        /* Both independently written CBND readers coexist in one executable
         * and accept the same bytes, without a duplicate external encoder. */
        assert(!nl_validate(NL_STORAGE_BUNDLE,wire.data,wire.bytes,id.volume));
        struct security_subject subject={.credential={.version=1,.size=64,.uid=1000,.group_count=1,.groups={545}},.live=true};
        struct nl_folder_result r={0};
        int lookup=nl_folder_resolve(&g,&subject,5,1000,10,&r);
        printf("desktop=%d:%s\n",lookup,lookup?"":r.path);
        if(!lookup) {
            assert(r.definition->policy==POLICY_PROFILE && r.owner_key==1100);
            assert(!strcmp(r.definition->resource,"folder.desktop"));
            assert(!nl_folder_resolve(&g,&subject,18,1000,10,&r));
            assert(strstr(r.path,layout?"/AppData/Local/Temp":"/Local Settings/Temp"));
            subject.credential.uid=500;
            assert(!nl_folder_resolve(&g,&subject,4,500,10,&r));
            assert(strstr(r.path,layout?"CiukiAdministrator":"u000001f4"));
            subject.credential.uid=501;
            assert(!nl_folder_resolve(&g,&subject,4,501,10,&r));
            subject.credential.uid=0;
            assert(nl_folder_resolve(&g,&subject,4,0,10,&r)==-EACCES);
            subject.credential.uid=1000;
        }
        assert(nl_folder_resolve(&g,&subject,5,501,10,&r)==-EACCES);
        assert(nl_folder_resolve(&g,&subject,5,0,10,&r)==-EACCES);
        assert(nl_folder_resolve(&g,&subject,5,1000,9,&r)==-ESTALE);
        assert(nl_folder_resolve(&g,&subject,999,1000,10,&r)==-ENOENT);
        subject.live=false; assert(nl_folder_resolve(&g,&subject,5,1000,10,&r)==-EACCES); subject.live=true;
        struct nl_generation saved=g;
        fail_alloc=true;
        assert(acct_layout_generation(&store,layout,wire,blobs,&id,&g)==-ENOMEM);
        assert(!memcmp(&saved,&g,sizeof(g))); fail_alloc=false;
        printf("generation=%llu owner=%llu\n",(unsigned long long)g.account_generation,(unsigned long long)g.owner_generation);
    }
    for(unsigned i=0;i<NL_BLOBS;i++) free((void *)blobs[i].data);
    free((void *)wire.data); printf("bundle=%d\n",e); return e?1:0;
}
struct names { const char *occupied; const char *fallback; uint8_t short_name[11]; int error; unsigned calls; };
static int name_candidate(void *ctx,const char *folder,uint8_t short_name[11])
{
    struct names *n=ctx; n->calls++;
    if(n->error) return n->error;
    if((n->occupied && !strcmp(n->occupied,folder)) || (n->fallback && !strcmp(n->fallback,folder))) return -EEXIST;
    memcpy(short_name,n->short_name,11); return 0;
}
static struct nl_allocation allocation_identity(void)
{
    struct nl_allocation a={.identity={1,77,42,10},.uid=1000,.state=3,.owner_key=1100,.owner_generation=20,
        .account_generation=8,.sid={1,2,3},.account_sha256={1}};
    strcpy(a.old_root,"/Windows/Profiles/u000003e8"); return a;
}
static void allocation_tests(void)
{
    struct names n={.short_name={'A','L','I','C','E',' ',' ',' ',' ',' ',' '}};
    struct acct_layout_names names={&n,name_candidate};
    struct acct_record account={.uid=1000,.name="Alice"};
    struct nl_allocation identity=allocation_identity(),a={0};
    assert(!acct_layout_allocate(&account,&identity,0,false,&names,&a));
    assert(!strcmp(a.root,"/CiukiOS/Users/Alice") && !strcmp(a.login,"Alice"));
    static const char *const devices[]={"CON","con","PRN","AUX","NUL","COM1","com9","LPT1","lpt9"};
    for(unsigned i=0;i<sizeof(devices)/sizeof(*devices);i++) {
        memset(account.name,0,32); strcpy(account.name,devices[i]);
        assert(acct_layout_allocate(&account,&identity,0,false,&names,&a)==-EEXIST);
        assert(!acct_layout_allocate(&account,&identity,0,true,&names,&a));
        assert(strstr(a.folder,"-000003e8"));
    }
    strcpy(account.name,"Alice"); n.occupied="Alice";
    assert(!acct_layout_allocate(&account,&identity,0,true,&names,&a));
    assert(!strcmp(a.folder,"Alice-000003e8"));
    n.fallback="Alice-000003e8";
    struct nl_allocation saved=a;
    assert(acct_layout_allocate(&account,&identity,0,true,&names,&a)==-EEXIST);
    assert(!memcmp(&a,&saved,sizeof(a)));
    n.occupied=n.fallback=0; n.error=-EIO;
    assert(acct_layout_allocate(&account,&identity,0,true,&names,&a)==-EIO); n.error=0;
    memset(account.name,'a',31); account.name[31]=0;
    n.occupied=account.name; assert(!acct_layout_allocate(&account,&identity,0,true,&names,&a));
    assert(strlen(a.folder)==40 && strlen(a.root)==55);
    uint8_t wire[1024]={0},body[56]={0}; size_t used;
    assert(!nl_allocation_encode(&a,wire+512,512,&used));
    memcpy(body,"CAFR",4); nl_put32(body+4,1); nl_put32(body+8,512); nl_put64(body+16,512);
    sha256(wire+512,512,body+24);
    assert(!nl_record_build(NL_TABLE,&identity.identity,body,56,wire,512,&used));
    struct nl_table retained; assert(!nl_table_read(NL_ALLOCATION,(struct nl_blob){wire,1024},&identity.identity,&retained));
    /* Same uid cannot allocate again on rename; the caller retains CAFR. */
    memset(account.name,0,32); strcpy(account.name,"Renamed");
    assert(acct_layout_allocate(&account,&identity,&retained,true,&names,&a)==-EEXIST);
    identity.uid=1001; account.uid=1001; n.occupied=0;
    memcpy(n.short_name,wire+512+181,11);
    assert(acct_layout_allocate(&account,&identity,&retained,true,&names,&a)==-EEXIST);
    identity.uid=1000; account.uid=1000; memset(account.name,0,32); strcpy(account.name,"../bad");
    assert(acct_layout_allocate(&account,&identity,0,true,&names,&a)==-EINVAL);
    /* Reserved aliases and malformed imported names never pass as folders. */
    const char *const bad[]={"CON.txt","CONIN$","CONOUT$","Alice.","Alice ",".","..","a/b","a\\b","a:b",""};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        char root[64]={0}; snprintf(root,64,"/CiukiOS/Users/%s",bad[i]); assert(!nl_native_root(root));
    }
    /* Detached OWNER v1 wire stays byte-compatible and cannot be admitted by
     * the installed legacy decoder just because a native record exists. */
    struct owner_request *q=calloc(1,sizeof(*q)),*decoded=calloc(1,sizeof(*decoded)); assert(q && decoded);
    q->sid[0]=1; q->volume=77; q->transaction=42; q->accounts_generation=8; q->count=1;
    q->accounts_digest[0]=q->manifest_digest[0]=1;
    q->bindings[0]=(struct owner_binding){.uid=1000,.action=OWNER_CREATE,.volume=77};
    strcpy(q->bindings[0].path,"/CiukiOS/Users/Alice");
    assert(owner_request_encode(q,1,wire,sizeof(wire),&used)==-EINVAL);
    assert(!owner_request_encode_layout(q,1,wire,sizeof(wire),&used,1)); unsigned op;
    assert(owner_request_decode(decoded,&op,wire,used)==-EINVAL);
    assert(!owner_request_decode_layout(decoded,&op,wire,used,1));
    assert(!memcmp(q->bindings,decoded->bindings,sizeof(q->bindings)));
    q->count=2; q->bindings[1]=q->bindings[0]; q->bindings[1].uid=1001;
    strcpy(q->bindings[1].path,"/CiukiOS/Users/aLICE");
    assert(owner_request_encode_layout(q,1,wire,sizeof(wire),&used,1)==-EINVAL);
    free(q); free(decoded);
    struct policy_volume v={0}; struct owner_store *owners=calloc(1,sizeof(*owners)); assert(owners); owners->volume=77;
    assert(!policy_native_prepare(&v,77,1,owners)); assert(v.count==49 && !v.ready);
    assert(!policy_init(&v,77,1,true,false,false,owners)); assert(v.count==37 && v.ready);
    free(owners); native_views_tests(); puts("allocation, detached OWNER, offline policy: PASS");
}
int main(int argc,char **argv)
{
    setvbuf(stdout,0,_IONBF,0);
    int result=2;
    if(argc==2 && !strcmp(argv[1],"allocate")) { allocation_tests(); result=0; }
    else if(argc==4 && !strcmp(argv[1],"record")) result=record(atoi(argv[2]),argv[3]);
    else if(argc==4 && !strcmp(argv[1],"bundle")) result=bundle((unsigned)atoi(argv[2]),argv[3]);
    printf("result=%d\n",result); return result;
}
