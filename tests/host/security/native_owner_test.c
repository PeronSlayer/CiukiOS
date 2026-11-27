/* fx-layout R3-5/R3-6: the production kernel OWNER store and codecs on a
 * layout-1 system volume. The harness owns the kernel's layout fact
 * (native_layout_active, linked with --wrap); everything else is the
 * fixture of owner_policy_test.c, whose own main stays unused (--wrap=main).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "owner_policy_test.c"
#include "../../../src/kernel/fs/native_layout_names.h"

static bool layout1;
bool __wrap_native_layout_active(void);
bool __wrap_native_layout_active(void) { return layout1; }

/* Replace binding i's root (and its manifest row) by a path; reseal. */
static void set_root(struct owner_fake *f,unsigned i,const char *path)
{
    struct owner_binding *b=&f->request.bindings[i]; memset(b->path,0,64); memcpy(b->path,path,strlen(path));
    uint8_t *p=f->manifest.data+64+256*i; memcpy(p+16,b->path,64);
    sha256(f->manifest.data,f->manifest.bytes,f->request.manifest_digest);
}
static void native_batch(struct owner_fake *f,uint64_t g)
{
    make_batch(f,3,g,false);
    set_root(f,0,"/CiukiOS/Users/CiukiAdministrator"); set_root(f,1,"/CiukiOS/Users/Guest"); set_root(f,2,"/CiukiOS/Users/CiukiUser");
}
static int encodes(const struct owner_request *q)
{ uint8_t body[OWNER_REQUEST_MAX]; size_t n=0; return owner_request_encode(q,OWNER_RESERVE,body,sizeof(body),&n); }
static void single(struct owner_fake *f,uint32_t uid,uint64_t g,const char *path,const struct owner_store *s)
{
    make_single(f,uid,g); set_root(f,0,path); f->request.owner_generation=s->generation;
}
static void commit(struct owner_fake *f,struct owner_store *s)
{
    uint8_t reply[OWNER_REPLY_MAX]; f->intent=0;
    CHECK(!call(s,&f->request,OWNER_RESERVE,reply)); CHECK(!call(s,&f->request,OWNER_PREPARE,reply));
    f->intent=1; CHECK(!call(s,&f->request,OWNER_COMMIT,reply));
    memcpy(f->account_digest,f->request.accounts_digest,32); f->accounts=f->request.transaction; f->intent=0;
}
static void test_native_roots(void)
{
    struct owner_fake f; struct owner_store *s=calloc(1,sizeof(*s)); CHECK(s); uint8_t reply[OWNER_REPLY_MAX];
    char root[64]={0};
    /* Layout 0 (and a harness without the namespace module): unchanged. */
    layout1=false; fresh_store(&f,s); native_batch(&f,1);
    strcpy(root,"/CiukiOS/Users/CiukiUser"); CHECK(!owner_profile_root(root));
    memset(root,0,64); strcpy(root,"/Windows/Profiles/u000003e8"); CHECK(owner_profile_root(root));
    CHECK(encodes(&f.request)==-EINVAL);
    make_batch(&f,3,1,false); CHECK(!encodes(&f.request));
    owner_close(s); fake_destroy(&f);

    /* Layout 1: the first-boot batch of the three built-in accounts. */
    layout1=true; fresh_store(&f,s); native_batch(&f,1);
    memset(root,0,64); strcpy(root,"/CiukiOS/Users/CiukiUser"); CHECK(owner_profile_root(root));
    memset(root,0,64); strcpy(root,"/Windows/Profiles/u000003e8"); CHECK(owner_profile_root(root));
    commit(&f,s);
    struct owner_record r;
    CHECK(s->profile_count==3 && !owner_profile(s,500,&r) && !strcmp(r.binding.path,"/CiukiOS/Users/CiukiAdministrator"));
    CHECK(!owner_profile(s,501,&r) && !strcmp(r.binding.path,"/CiukiOS/Users/Guest"));
    CHECK(!owner_profile(s,1000,&r) && !strcmp(r.binding.path,"/CiukiOS/Users/CiukiUser"));
    /* Occupancy folds case: the collision provider of ACCOUNT's allocation. */
    CHECK(owner_root_occupied(s,31,"/CiukiOS/Users/CIUKIUSER")==1 && owner_root_occupied(s,31,"/ciukios/users/guest")==1 &&
          !owner_root_occupied(s,31,"/CiukiOS/Users/Alice"));

    /* Syntax the layout-1 codec refuses: device names, folded duplicates in
     * one batch, an overlong folder, a root outside the users folder. */
    static const char *const refused[]={"/CiukiOS/Users/CON","/CiukiOS/Users/lpt1","/CiukiOS/Users/",
        "/CiukiOS/Users/a/b","/CiukiOS/Users/a..b","/CiukiOS/Users/a ","/CiukiOS/Users/nul.b","/CiukiOS/Shared/Alice","/CiukiOS/Users/abcdefghijklmnopqrstuvwxyz01234-000003e99"};
    for(unsigned i=0;i<sizeof(refused)/sizeof(*refused);i++) { single(&f,1001,2,refused[i],s); CHECK(encodes(&f.request)==-EINVAL); }
    native_batch(&f,2); set_root(&f,2,"/CiukiOS/Users/GUEST"); CHECK(encodes(&f.request)==-EINVAL);
    /* img53L: inner spaces and dots spell a folder (Windows XP profiles). */
    single(&f,1001,2,"/CiukiOS/Users/John Smith",s); CHECK(!encodes(&f.request));
    single(&f,1001,2,"/CiukiOS/Users/a.b",s); CHECK(!encodes(&f.request));
    /* The longest allocation (31-byte login and the uid suffix) is admitted. */
    single(&f,1001,2,"/CiukiOS/Users/abcdefghijklmnopqrstuvwxyz01234-000003e9",s); CHECK(!encodes(&f.request));

    /* A new account never lands on an existing folder, whatever its case. */
    unsigned events=f.events;
    single(&f,1001,2,"/CiukiOS/Users/ciukiuser",s); CHECK(call(s,&f.request,OWNER_RESERVE,reply)==-EEXIST && f.events==events);
    /* A new (not imported) account of a layout-1 volume is native only. */
    single(&f,1001,2,"/Windows/Profiles/u000003e9",s); CHECK(call(s,&f.request,OWNER_RESERVE,reply)==-EIO && f.events==events);
    CHECK(s->ready && !s->active && s->profile_count==3);
    single(&f,1001,2,"/CiukiOS/Users/Alice",s); commit(&f,s);
    CHECK(s->profile_count==4 && !owner_profile(s,1001,&r) && !strcmp(r.binding.path,"/CiukiOS/Users/Alice"));

    /* Retire Alice: the root stays hers, reserved and occupied. */
    single(&f,1001,3,"/CiukiOS/Users/Alice",s);
    struct owner_binding *b=&f.request.bindings[0]; b->action=OWNER_RETIRE; b->key=r.binding.key; b->generation=r.binding.generation;
    fs_wr32(f.manifest.data+64+8,OWNER_RETIRE); op64(f.manifest.data+64+240,b->key);
    sha256(f.manifest.data,f.manifest.bytes,f.request.manifest_digest); commit(&f,s);
    CHECK(owner_profile(s,1001,&r)==-EACCES && owner_root_occupied(s,31,"/CiukiOS/Users/ALICE")==1);
    events=f.events;
    single(&f,1002,4,"/CiukiOS/Users/Alice",s); CHECK(call(s,&f.request,OWNER_RESERVE,reply)==-EEXIST && f.events==events);
    single(&f,1002,4,"/CiukiOS/Users/Alice-000003ea",s); commit(&f,s);
    CHECK(!owner_profile(s,1002,&r) && !strcmp(r.binding.path,"/CiukiOS/Users/Alice-000003ea") && s->profile_count==5);

    /* The store round-trips on layout 1, receipts included... */
    owner_close(s); fake_cut(&f); struct owner_backend io=fake_backend(&f);
    CHECK(!owner_open(s,&io,owner_sid,31,false) && s->profile_count==5 && s->profiles[3].retired);
    CHECK(!owner_profile(s,1000,&r) && !strcmp(r.binding.path,"/CiukiOS/Users/CiukiUser"));
    CHECK(!call(s,&f.request,OWNER_STATUS,reply) && fs_rd32(reply+8)==OWNER_COMMITTED);
    /* ...and is refused whole, never reinterpreted, by a layout-0 kernel. */
    owner_close(s); layout1=false; CHECK(owner_open(s,&io,owner_sid,31,false)==-EIO);
    owner_close(s); fake_destroy(&f);

    /* Retained legacy roots of imported accounts are still admitted on a
     * layout-1 volume, beside native built-ins. */
    layout1=true; fresh_store(&f,s); make_batch(&f,4,1,true);
    set_root(&f,0,"/CiukiOS/Users/CiukiAdministrator"); set_root(&f,1,"/CiukiOS/Users/Guest");
    commit(&f,s);
    CHECK(!owner_profile(s,1000,&r) && !strcmp(r.binding.path,"/Windows/Profiles/u00000001"));
    CHECK(!owner_profile(s,501,&r) && !strcmp(r.binding.path,"/CiukiOS/Users/Guest"));
    owner_close(s); fake_cut(&f); io=fake_backend(&f); CHECK(!owner_open(s,&io,owner_sid,31,false) && s->profile_count==4);
    owner_close(s); fake_destroy(&f); layout1=false; free(s);
}

int __wrap_main(void);
int __wrap_main(void)
{
    setvbuf(stdout,0,_IONBF,0); subject_fixture();
    test_native_roots();
    /* The layout-0 suite of the same fixture still passes beside it. */
    test_batches_and_cuts(3,false); test_profile_limit_and_retirement();
    struct process *account=proc_find(security_subject_pid(account_peer)); CHECK(account);
    security_subject_put(account_peer); account_peer=0; stop_collect(account);
    for(unsigned i=0;i<CIUKI_OPEN_MAX;i++) if(proc_supervisor()->fds[i].object) CHECK(!desktop_close(proc_supervisor(),(int32_t)i));
    kfree(supervisor_task); supervisor_task=0; CHECK(!pages_used && !heap_blocks && !fs_host_contig_live); free(ram); ram=0;
    printf("PASS fx-layout OWNER: native roots only on layout 1, folded occupancy, native-only new accounts, retained retired and imported roots, store round trip, checks=%u\n",checks);
    return 0;
}
