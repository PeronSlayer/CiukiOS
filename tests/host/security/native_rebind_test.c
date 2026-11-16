/* Real ACCOUNT service, OWNER, FAT and namespace fixture. Only the device,
 * process harness and native syscall transport are simulated (H15).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "system_owner_test.c"
#include "../../../src/kernel/fs/native_plan.h"
#include "../../../src/kernel/fs/native_executor.h"
#include <stdatomic.h>

static struct nl_plan_account mappings[OWNER_PROFILES];
static unsigned mapping_count;
static struct nl_namespace names;
static uint64_t saved_keys[OWNER_PROFILES],saved_locators[OWNER_PROFILES],saved_generations[OWNER_PROFILES];
static bool saved_retired[OWNER_PROFILES];
static uint8_t account_hash[32];
static uint64_t prior_generation;

static void layout_mount(const char *image)
{
    sys_disk=calloc(1,sizeof(*sys_disk)); sys_cache=calloc(1,sizeof(*sys_cache));
    volume_vfs=calloc(1,sizeof(*volume_vfs)); system_volume=calloc(1,sizeof(*system_volume));
    CHECK(sys_disk && sys_cache && volume_vfs && system_volume);
    CHECK(!fake_open(sys_disk,image)); CHECK(!cache_init(sys_cache,0)); vfs_init(volume_vfs);
    CHECK(!fat_mount(system_volume,sys_cache,&sys_disk->dev,2048,sys_disk->dev.capacity-2048,true));
    CHECK(!vfs_attach(volume_vfs,2,system_volume)); CHECK(!vfs_table_init(volume_vfs,&service_table,2));
    volume_id=(uint64_t)2048<<32|system_volume->volume_serial;
}
static void file_hash(const char *name,uint8_t out[32])
{
    int directory=0; uint64_t size=0; CHECK(!t_stat(0,name,&directory,&size) && !directory);
    uint8_t *p=malloc(size?size:1); CHECK(p); size_t got=0;
    CHECK(!t_read(0,name,0,p,size,&got) && got==size); sha256(p,size,out); free(p);
}
static void parents(const char *path)
{
    char physical[FS_PATH_BYTES]; CHECK(!native(path,physical)); CHECK(!make_parents(physical));
    int e=t_mkdir(0,path); CHECK(!e || e==-EEXIST);
}
static void record_evidence(void)
{
    struct owner_store *s=volume_vfs->policy[2]->owners; prior_generation=s->generation;
    for(unsigned i=0;i<s->profile_count;i++) {
        saved_keys[i]=s->profiles[i].binding.key; saved_locators[i]=s->profiles[i].binding.locator;
        saved_generations[i]=s->profiles[i].binding.generation;
        saved_retired[i]=s->profiles[i].retired;
    }
    file_hash("/System/Security/accounts.db",account_hash);
}
static void choose_roots(void)
{
    CHECK(native_layout_accounts(&service_table,mappings,OWNER_PROFILES,&mapping_count)==-EBUSY);
    record_evidence(); owner_system_detach();
    unsigned writes=sys_disk->writes; uint64_t sequence=system_volume->mutation_sequence;
    CHECK(native_layout_accounts(&service_table,mappings,2,&mapping_count)==-ENOSPC && !mapping_count);
    CHECK(!native_layout_accounts(&service_table,mappings,OWNER_PROFILES,&mapping_count) && mapping_count==4);
    CHECK(!strcmp(mappings[0].new_root,"/CiukiOS/Users/CiukiAdministrator"));
    CHECK(!strcmp(mappings[1].new_root,"/CiukiOS/Users/Guest"));
    CHECK(!strcmp(mappings[2].new_root,"/CiukiOS/Users/CiukiUser"));
    CHECK(!strcmp(mappings[3].new_root,"/CiukiOS/Users/Alice"));
    struct nl_plan_account again[OWNER_PROFILES]; unsigned n=0;
    CHECK(!native_layout_accounts(&service_table,again,OWNER_PROFILES,&n) && n==mapping_count &&
          !memcmp(again,mappings,n*sizeof(*again)));
    CHECK(sys_disk->writes==writes && system_volume->mutation_sequence==sequence);
    /* Real case/SFN lookup collisions; an occupied fallback never overwrites. */
    parents("/CiukiOS/Users/ALICE");
    CHECK(!native_layout_accounts(&service_table,again,OWNER_PROFILES,&n));
    CHECK(!strcmp(again[3].new_root,"/CiukiOS/Users/Alice-000003e9"));
    parents("/CiukiOS/Users/Alice-000003e9"); writes=sys_disk->writes;
    CHECK(native_layout_accounts(&service_table,again,OWNER_PROFILES,&n)==-EEXIST && !n && sys_disk->writes==writes);
    CHECK(!t_rmdir(0,"/CiukiOS/Users/Alice-000003e9")); CHECK(!t_rmdir(0,"/CiukiOS/Users/ALICE"));
    CHECK(!native_layout_accounts(&service_table,mappings,OWNER_PROFILES,&mapping_count));
    puts("PASS root plan: uid order, actual long/short lookup, collisions, occupied fallback, deterministic zero-write dry run");
}
static void move_children(const char *from,const char *to)
{
    parents(to);
    for(;;) {
        char pattern[FS_PATH_BYTES]; ksnprintf(pattern,sizeof(pattern),"C:%s/*",from);
        struct vfs_find find; struct fat_entry entry;
        int e=vfs_find_first(&service_table,pattern,FAT_ATTR_DIR|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM,&find,&entry);
        while(!e && (!strcmp(entry.name,".") || !strcmp(entry.name,".."))) e=vfs_find_next(&service_table,&find,&entry);
        if(e==-ENOENT) break;
        CHECK(!e); char source[FS_PATH_BYTES],target[FS_PATH_BYTES];
        ksnprintf(source,sizeof(source),"%s/%s",from,entry.name); ksnprintf(target,sizeof(target),"%s/%s",to,entry.name);
        CHECK(!t_rename(0,source,target));
    }
    CHECK(!t_rmdir(0,from));
}
static void move_roots(bool inverse)
{
    for(unsigned i=0;i<mapping_count;i++) {
        const char *from=inverse?mappings[i].new_root:mappings[i].old_root;
        const char *to=inverse?mappings[i].old_root:mappings[i].new_root;
        /* Profile 1000 models the planner's split root and nested moves. */
        if(i==2) move_children(from,to); else CHECK(!t_rename(0,from,to));
    }
    CHECK(!t_rename(0,inverse?"/CiukiOS/System/Security":"/System/Security",
                         inverse?"/System/Security":"/CiukiOS/System/Security"));
    CHECK(!vfs_flush_drive(&service_table,2));
}
static void bind_layout(bool native)
{
    layout_fact=native;
    if(native) {
        nl_namespace_init(&names,1); CHECK(!nl_namespace_defaults(&names));
        for(unsigned i=0;i<mapping_count;i++) CHECK(!nl_namespace_add(&names,mappings[i].old_root,mappings[i].new_root,NL_NS_USER,mappings[i].uid,0,false));
        CHECK(!native_layout_bind(volume_vfs,2,&names));
    }
    CHECK(!owner_system_attach(volume_vfs,2,volume_id,false));
    CHECK(owner_system_state()==OWNER_SYSTEM_OPEN);
}
static void unbind_layout(void)
{
    owner_system_detach(); native_layout_unbind(volume_vfs); nl_namespace_free(&names); layout_fact=false;
}
static void retained_and_device(void)
{
    bind_layout(false); struct acct_store tables=service_tables();
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    CHECK(acct_server_open(&service_server,0)==1 && service_server.service.available);
    struct acct_service *s=&service_server.service; struct acct_db *next=malloc(sizeof(*next)); CHECK(next);
    *next=s->db; next->generation=s->store.high_generation+1; memset(next->records[3].name,0,32); strcpy(next->records[3].name,"CON");
    int e=acct_store_local_commit(&s->store,&s->db,next);
    if(e) printf("device rename commit=%d old=%llu next=%llu high=%llu\n",e,(unsigned long long)s->db.generation,(unsigned long long)next->generation,(unsigned long long)s->store.high_generation);
    CHECK(!e); s->db=*next;
    acct_server_close(&service_server); owner_system_detach();
    CHECK(!native_layout_accounts(&service_table,mappings,OWNER_PROFILES,&mapping_count));
    CHECK(!strcmp(mappings[3].new_root,"/CiukiOS/Users/CON-000003e9"));
    bind_layout(false); tables=service_tables(); CHECK(!acct_server_init(&service_server,&tables,0));
    CHECK(acct_server_open(&service_server,0)==1 && service_server.service.available); s=&service_server.service;
    *next=s->db; next->generation=s->store.high_generation+1; next->count=3; memset(&next->records[3],0,sizeof(next->records[3]));
    CHECK(!acct_store_commit(&s->store,&s->db,next,NULL,0)); s->db=*next;
    /* Recreate an ordinary user with a fresh uid; the old key stays retired. */
    next->generation=s->store.high_generation+1; next->count=4; next->next_uid=1003;
    next->records[3]=(struct acct_record){.uid=1002,.groups=ACCT_STANDARD}; strcpy(next->records[3].name,"Jos\xc3\xa9");
    CHECK(!acct_store_commit(&s->store,&s->db,next,NULL,0)); s->db=*next; free(next);
    acct_server_close(&service_server); record_evidence(); owner_system_detach();
    CHECK(!native_layout_accounts(&service_table,mappings,OWNER_PROFILES,&mapping_count) && mapping_count==5);
    CHECK(mappings[3].uid==1001 && !strcmp(mappings[3].new_root,"/CiukiOS/Users/u000003e9-000003e9"));
    char expected[64]; CHECK(!acct_profile_root(1,1002,"Jos\xc3\xa9",NULL,expected));
    CHECK(mappings[4].uid==1002 && !strcmp(mappings[4].new_root,"/CiukiOS/Users/u000003ea") &&
          !memcmp(mappings[4].new_root,expected,64));
    /* An occupied u<uid> is an error, never a different account's root. */
    struct nl_plan_account again[OWNER_PROFILES]; unsigned n=0;
    parents(expected); unsigned writes=sys_disk->writes;
    CHECK(native_layout_accounts(&service_table,again,OWNER_PROFILES,&n)==-EEXIST && !n && sys_disk->writes==writes);
    CHECK(!t_rmdir(0,expected));
    CHECK(!native_layout_accounts(&service_table,again,OWNER_PROFILES,&n) && n==mapping_count &&
          !memcmp(again,mappings,n*sizeof(*again)));
    CHECK(saved_retired[3] && !saved_retired[4] && saved_keys[3]!=saved_keys[4]);
    puts("PASS import edges: device suffix, non-ASCII login maps exactly as ACCOUNT to u<uid>, occupied fallback refuses, retired root reserved");
}
static void verify_records(bool inverse)
{
    bind_layout(!inverse); struct owner_store *s=volume_vfs->policy[2]->owners;
    CHECK(s->profile_count==mapping_count && s->generation>prior_generation && s->generation==s->generation_high);
    for(unsigned i=0;i<mapping_count;i++) {
        struct owner_record *r=&s->profiles[i];
        CHECK(r->binding.key==saved_keys[i] && r->binding.locator==saved_locators[i] &&
              r->binding.generation>saved_generations[i] && r->binding.generation==s->generation && r->retired==saved_retired[i]);
        CHECK(!strcmp(r->binding.path,inverse?mappings[i].old_root:mappings[i].new_root));
        struct ciuki_security_profile p;
        if(r->retired) { CHECK(owner_system_profile(mappings[i].uid,&p)==-EACCES); continue; }
        CHECK(!owner_system_profile(mappings[i].uid,&p) && !security_owner_verify(&p));
        p.owner_generation_lo=(uint32_t)saved_generations[i]; p.owner_generation_hi=(uint32_t)(saved_generations[i]>>32);
        CHECK(security_owner_verify(&p)==-EIO);
    }
    uint8_t hash[32]; file_hash("/System/Security/accounts.db",hash); CHECK(!memcmp(hash,account_hash,32));
    prior_generation=s->generation;
    for(unsigned i=0;i<mapping_count;i++) saved_generations[i]=s->profiles[i].binding.generation;
}
static void service_restart(bool native,bool make_receipt,bool executor)
{
    struct acct_store tables=service_tables(); layout_fact=native;
    /* img53L: a layout-1 volume carries its sealed baseline marker in the
     * pinned /System/Update anchor (the executor or the image builder writes
     * it); the allocation table reads it for each native root. */
    if(native) {
        static const char marker[]="CIUKI-NATIVE-LAYOUT 1\nend\n"; struct fat_entry entry;
        int made=vfs_mkdir(&service_table,"C:/System/Update",0); CHECK(!made || made==-EEXIST || made==-FS_EEXIST);
        if(vfs_stat(&service_table,"C:/System/Update/NATIVE.LAY",&entry))
            CHECK(!t_write(NULL,"/System/Update/NATIVE.LAY",0,marker,sizeof(marker)-1));
    }
    CHECK(!acct_owner_kernel_identity(&owner_link,NULL,NULL)); CHECK(tables.owner.layout(tables.owner.ctx)==(int)native);
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    CHECK(acct_server_open(&service_server,0)==1 && service_server.service.available);
    struct acct_service *s=&service_server.service;
    if(executor) {
        CHECK(s->db.count==5 && s->db.records[3].uid==1001 &&
              !strcmp(s->db.records[3].name,"John Smith"));
        CHECK(s->db.records[4].uid==1002 && !strcmp(s->db.records[4].name,"\xc3\x89lodie"));
    } else {
        CHECK(s->db.count==4 && s->db.records[3].uid==1002 &&
              !strcmp(s->db.records[3].name,"Jos\xc3\xa9"));
    }
    for(unsigned i=0;i<mapping_count;i++) {
        char root[64]={0}; struct acct_owner_binding b={0};
        if(saved_retired[i]) { CHECK(s->store.owner.binding(s->store.owner.ctx,volume_id,mappings[i].uid,root,&b)==-EACCES); continue; }
        CHECK(!s->store.owner.binding(s->store.owner.ctx,volume_id,mappings[i].uid,root,&b));
        CHECK(!strcmp(root,native?mappings[i].new_root:mappings[i].old_root) && b.generation==saved_generations[i]);
    }
    /* Native receipt history must remain readable after inverse publication. */
    if(make_receipt) {
        struct acct_db *next=malloc(sizeof(*next)); CHECK(next); *next=s->db; next->generation=s->store.high_generation+1;
        CHECK(!acct_store_commit(&s->store,&s->db,next,NULL,0)); s->db=*next; free(next);
        file_hash("/System/Security/accounts.db",account_hash);
    }
    /* Independently validate a detached checkpoint with an eligible prefix
     * floor. Borrow settled receipts; do not compact the installed store. */
    struct owner_store *copy=malloc(sizeof(*copy)); uint8_t *image=malloc(ACCT_CHECKPOINT_MAX); CHECK(copy && image);
    *copy=*volume_vfs->policy[2]->owners; CHECK(copy->receipt_count>1);
    copy->floor=copy->receipts[0]->transaction; copy->receipt_count--;
    memmove(copy->receipts,copy->receipts+1,copy->receipt_count*sizeof(copy->receipts[0]));
    size_t image_bytes=0; uint64_t floor=0;
    CHECK(!owner_checkpoint_image(copy,s->db.generation,account_hash,s->store.high_generation,s->store.high_uid,
                                 image,ACCT_CHECKPOINT_MAX,&image_bytes,&floor));
    CHECK(!acct_checkpoint_validate(&s->store,&s->db,image,image_bytes,floor)); free(image); free(copy);
    /* Below the receipt retention threshold there is no compactable floor. */
    int checkpoint=acct_owner_checkpoint(&s->store,&s->db,1); CHECK(!checkpoint || checkpoint==-EAGAIN);
    acct_server_close(&service_server);
    puts("PASS ACCOUNT restart: committed OWNER roots/generations for builtins and ordinary users, credentials unchanged, receipt history valid");
}
static void discard_cache(const struct fat_volume *baseline,bool reset)
{
    vfs_table_destroy(&service_table); vfs_destroy(volume_vfs); fake_power_loss(sys_disk);
    cache_destroy(sys_cache); CHECK(!cache_init(sys_cache,0));
    if(reset) fake_reset(sys_disk);
    *system_volume=*baseline; system_volume->cache=sys_cache;
    vfs_init(volume_vfs); CHECK(!vfs_attach(volume_vfs,2,system_volume)); CHECK(!vfs_table_init(volume_vfs,&service_table,2));
}
static void cut_matrix(bool inverse)
{
    struct fat_volume *baseline=malloc(sizeof(*baseline)); CHECK(baseline); *baseline=*system_volume;
    sys_disk->undo_enabled=true; sys_disk->events=0;
    CHECK(!native_layout_rebind(&service_table,mappings,mapping_count,inverse)); unsigned events=sys_disk->events;
    CHECK(events); discard_cache(baseline,true);
    unsigned closed=0,recovered=0;
    for(unsigned mode=0;mode<3;mode++) for(unsigned cut=1;cut<=events;cut++) {
        sys_disk->reorder=true; sys_disk->cut_mode=mode; sys_disk->events=0; sys_disk->cut_at=cut;
        CHECK(native_layout_rebind(&service_table,mappings,mapping_count,inverse)<0);
        discard_cache(baseline,false); sys_disk->reorder=false;
        /* Cut the resumed publication again at each event ordinal too. An
         * already published set may have no writes and return success. */
        sys_disk->events=0; sys_disk->cut_at=cut;
        int repeated=native_layout_rebind(&service_table,mappings,mapping_count,inverse);
        CHECK(!repeated || repeated==-EIO);
        discard_cache(baseline,false);
        int e=native_layout_rebind(&service_table,mappings,mapping_count,inverse);
        if(e) { CHECK(e==-EIO); closed++; }
        else {
            recovered++; bind_layout(!inverse);
            struct owner_store *s=volume_vfs->policy[2]->owners;
            for(unsigned i=0;i<mapping_count;i++) CHECK(!strcmp(s->profiles[i].binding.path,inverse?mappings[i].old_root:mappings[i].new_root));
            unbind_layout();
        }
        discard_cache(baseline,true);
    }
    sys_disk->undo_enabled=false; free(baseline);
    CHECK(!native_layout_rebind(&service_table,mappings,mapping_count,inverse));
    printf("PASS %s cuts: %u device events x 3 cache subsets with repeated resume cuts; %u recovered, %u protected EIO; no partial admitted set\n",inverse?"inverse":"forward",events,recovered,closed);
}
static void damaged_records(void)
{
    uint8_t markers[2][48]; size_t n=0; char path[128];
    for(unsigned i=0;i<2;i++) {
        ksnprintf(path,sizeof(path),"/CiukiOS/System/Security/Owner/commit.%u",i);
        CHECK(!t_read(0,path,0,markers[i],48,&n) && n==48);
    }
    unsigned slot=ow64(markers[1])>ow64(markers[0])?1:0;
    ksnprintf(path,sizeof(path),"/CiukiOS/System/Security/Owner/store.%u",slot);
    uint64_t offset=ow64(markers[slot]+8)-1; uint8_t byte=0;
    CHECK(!t_read(0,path,offset,&byte,1,&n) && n==1); uint8_t torn=byte^1;
    CHECK(!t_write(0,path,offset,&torn,1)); CHECK(!vfs_flush_drive(&service_table,2)); unsigned writes=sys_disk->writes;
    CHECK(native_layout_rebind(&service_table,mappings,mapping_count,false)==-EIO && sys_disk->writes==writes);
    CHECK(!t_write(0,path,offset,&byte,1)); CHECK(!vfs_flush_drive(&service_table,2));
    ksnprintf(path,sizeof(path),"/CiukiOS/System/Security/Owner/commit.%u",slot);
    uint64_t empty=0; CHECK(!t_write(0,path,8,&empty,sizeof(empty))); CHECK(!vfs_flush_drive(&service_table,2)); writes=sys_disk->writes;
    CHECK(native_layout_rebind(&service_table,mappings,mapping_count,false)==-EIO && sys_disk->writes==writes);
    CHECK(!t_write(0,path,0,markers[slot],48)); CHECK(!vfs_flush_drive(&service_table,2));
    puts("PASS damaged records: selected snapshot hash and malformed commit marker fail closed without older-owner fallback or writes");
}
static void executor_migration(void)
{
    /* Real service publications: a space login and a Unicode login whose
     * folder cannot be spelled. Neither is an executor stand-in. */
    struct acct_store tables=service_tables();
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    CHECK(acct_server_open(&service_server,0)==1);
    struct acct_service *s=&service_server.service; struct acct_db *next=malloc(sizeof(*next)); CHECK(next);
    *next=s->db; next->generation=s->store.high_generation+1;
    memset(next->records[3].name,0,32); strcpy(next->records[3].name,"John Smith");
    CHECK(!acct_store_local_commit(&s->store,&s->db,next)); s->db=*next;
    uint64_t live_accounts=0,live_owners=0;
    CHECK(!owner_system_generations(&live_accounts,&live_owners) && live_accounts==s->db.generation &&
          live_accounts>volume_vfs->policy[2]->owners->committed_accounts_high);
    next->generation=s->store.high_generation+1; next->count=5; next->next_uid=1003;
    next->records[4]=(struct acct_record){.uid=1002,.groups=ACCT_STANDARD}; strcpy(next->records[4].name,"\xc3\x89lodie");
    CHECK(!acct_store_commit(&s->store,&s->db,next,NULL,0)); s->db=*next; free(next);
    acct_server_close(&service_server);
    /* Model an installed historical named root through a trusted fixture
     * publication, with the same directory identity/key/locator. Other roots
     * remain u<uid>, covering both old shapes in the same real migration. */
    struct owner_store *store=volume_vfs->policy[2]->owners;
    struct owner_record *named=&store->profiles[3];
    static const char historical[]="/Windows/Profiles/John Smith-000003e9";
    struct fat_entry entry;
    CHECK(!fat_lookup(system_volume,system_volume->root,"Windows",&entry));
    CHECK(!fat_lookup(system_volume,entry.first,"Profiles",&entry)); uint32_t parent=entry.first;
    CHECK(!fat_lookup(system_volume,parent,"u000003e9",&entry));
    int renamed=fat_rename_replace(system_volume,&entry,NULL,parent,"John Smith-000003e9",false);
    if(renamed) printf("historical fixture rename=%d readonly=%u reasons=%u\n",renamed,system_volume->readonly,system_volume->ro_reasons);
    CHECK(!renamed && !fat_commit(system_volume));
    memset(named->binding.path,0,64); strcpy(named->binding.path,historical); CHECK(!owner_persist(store));
    static const char historical_unicode[]="/Windows/Profiles/\xc3\x89lodie-000003ea";
    named=&store->profiles[4];
    CHECK(!fat_lookup(system_volume,parent,"u000003ea",&entry));
    CHECK(!fat_rename_replace(system_volume,&entry,NULL,parent,"\xc3\x89lodie-000003ea",false) && !fat_commit(system_volume));
    memset(named->binding.path,0,64); strcpy(named->binding.path,historical_unicode); CHECK(!owner_persist(store));
    CHECK(!t_write(0,"/Windows/Profiles/\xc3\x89lodie-000003ea/Documents/note.txt",0,"unicode owner",13));
    CHECK(!owner_system_generations(&live_accounts,&live_owners));
    record_evidence(); owner_system_detach();
    uint64_t accounts_generation=0,owners_generation=0;
    CHECK(!native_layout_generations(&service_table,&accounts_generation,&owners_generation));
    CHECK(accounts_generation==live_accounts && owners_generation==live_owners && owners_generation==prior_generation);
    CHECK(!native_layout_accounts(&service_table,mappings,OWNER_PROFILES,&mapping_count) && mapping_count==5);
    CHECK(!strcmp(mappings[3].old_root,historical) && !strcmp(mappings[3].new_root,"/CiukiOS/Users/John Smith"));
    CHECK(!strcmp(mappings[4].old_root,historical_unicode) && !strcmp(mappings[4].new_root,"/CiukiOS/Users/u000003ea"));
    /* The fallback is a real allocation, not an unconditional success. */
    parents("/CiukiOS/Users/u000003ea"); unsigned writes=sys_disk->writes;
    struct nl_plan_account collision[OWNER_PROFILES]; unsigned count=0;
    CHECK(native_layout_accounts(&service_table,collision,OWNER_PROFILES,&count)==-EEXIST && !count && sys_disk->writes==writes);
    CHECK(!t_rmdir(0,"/CiukiOS/Users/u000003ea"));
    CHECK(!t_write(0,"/System/Security/accounts.local.new",0,"pending",7)); writes=sys_disk->writes;
    uint64_t pending_accounts=1,pending_owners=1;
    CHECK(native_layout_generations(&service_table,&pending_accounts,&pending_owners)==-EBUSY &&
          !pending_accounts && !pending_owners && sys_disk->writes==writes);
    CHECK(!t_remove(0,"/System/Security/accounts.local.new"));
    for(unsigned i=3;i<5;i++) {
        const char *login=i==3?"John Smith":"\xc3\x89lodie"; char root[64];
        CHECK(!acct_profile_root(1,mappings[i].uid,login,NULL,root) && !strcmp(root,mappings[i].new_root));
    }
    struct nl_exec_request request={.action=NL_EXEC_MIGRATE,.generations=true,.volume=volume_id,
        .accounts=accounts_generation,.owners=owners_generation};
    parents("/System/Update");
    /* Both stale generations are refused by the actual boot executor before
     * any source disappears, including a valid CRC and the right volume. */
    for(unsigned stale=0;stale<2;stale++) {
        struct nl_exec_request bad=request; if(stale) bad.owners++; else bad.accounts++;
        CHECK(!nl_exec_request_write(&service_table,2,&bad)); unsigned result=0; bool user=false;
        CHECK(!nl_exec_boot(volume_vfs,2,volume_id,&result,&user) && result==NL_EXEC_REFUSED && !user);
        CHECK(exists_at(historical) && !exists_at(mappings[3].new_root));
    }
    CHECK(!t_remove(0,NL_EXEC_BAD)); CHECK(!nl_exec_request_write(&service_table,2,&request));
    unsigned result=0,admitted=0; bool user=false;
    CHECK(!nl_exec_boot(volume_vfs,2,volume_id,&result,&user) && result==NL_EXEC_MIGRATED && !user);
    CHECK(!nl_exec_admission(volume_vfs,2,&admitted) && admitted==1);
    verify_records(false); service_restart(true,true,true); unbind_layout();
    /* Service restart publishes a newer ACCOUNT generation during the trial.
     * An idle boot must still admit the complete native tree. */
    CHECK(!nl_exec_boot(volume_vfs,2,volume_id,&result,&user) && result==NL_EXEC_IDLE);
    CHECK(!nl_exec_admission(volume_vfs,2,&admitted) && admitted==1);
    CHECK(!native_layout_generations(&service_table,&accounts_generation,&owners_generation));
    CHECK(accounts_generation>request.accounts && owners_generation>=request.owners);
    request.action=NL_EXEC_ROLLBACK; CHECK(!nl_exec_request_write(&service_table,2,&request));
    CHECK(!nl_exec_boot(volume_vfs,2,volume_id,&result,&user) && result==NL_EXEC_ROLLED_BACK && user);
    verify_records(true); service_restart(false,false,true); unbind_layout();
    char data[16]={0}; size_t bytes=0;
    CHECK(!t_read(0,"/Windows/Profiles/\xc3\x89lodie-000003ea/Documents/note.txt",0,data,sizeof(data),&bytes) && bytes==13 && !memcmp(data,"unicode owner",13));
    CHECK(exists_at(historical));
    puts("PASS executor ACCOUNT/OWNER migration: numeric and named old roots, spaces, Unicode fallback, stale generations, service restart and inverse");
}
static int (*create_device_write)(struct blkdev *,uint64_t,uint32_t,const void *);
static atomic_uint create_writer_checks;
static atomic_int create_writer_error;
static struct vfs_table create_log_table;
static int create_log_fd;
static unsigned create_log_writes;
static int create_log_result;
static void *create_log(void *arg)
{
    (void)arg; uint8_t bytes[4096]; memset(bytes,0x51,sizeof(bytes));
    for(unsigned i=0;i<32;i++) {
        uint64_t at=0; size_t done=0;
        int e=vfs_seek(&create_log_table,create_log_fd,0,VFS_SEEK_SET,&at);
        if(!e) e=vfs_log_write(&create_log_table,create_log_fd,bytes,sizeof(bytes),sizeof(bytes),&done);
        if(e || done!=sizeof(bytes)) { create_log_result=e?e:-EIO; break; }
        create_log_writes++;
    }
    return NULL;
}
static int create_write(struct blkdev *d,uint64_t lba,uint32_t count,const void *data)
{
    /* Model the higher-priority storage writer getting a turn while the
     * real native CREATE's foreground barrier is in transport. */
    struct cache_device *state=NULL;
    for(unsigned i=0;i<CACHE_DEVICES;i++) if(sys_cache->devices[i].dev==d) state=&sys_cache->devices[i];
    if(state && state->barrier_active) {
        uint32_t now=fs_now_ms()+2000;
        int e=cache_writeback_tick(sys_cache,now);
        if(e || cache_writer_wait_ms(sys_cache,now,250)!=250) atomic_store(&create_writer_error,1);
        atomic_fetch_add(&create_writer_checks,1);
    }
    return create_device_write(d,lba,count,data);
}
static void create_native(void)
{
    CHECK(!native_layout_rebind(&service_table,mappings,mapping_count,false));
    bind_layout(true);
    static const char marker[]="CIUKI-NATIVE-LAYOUT 1\nend\n";
    parents("/System/Update"); CHECK(!t_write(NULL,"/System/Update/NATIVE.LAY",0,marker,sizeof(marker)-1));
    struct acct_store tables=service_tables();
    layout_fact=true; CHECK(!acct_owner_kernel_identity(&owner_link,NULL,NULL));
    CHECK(!acct_server_init(&service_server,&tables,0)); service_server.tree=&service_tree;
    CHECK(acct_server_open(&service_server,0)==1 && service_server.service.available);
    struct acct_service *s=&service_server.service;
    parents("/CiukiOS/System/Logs"); CHECK(!vfs_table_init(volume_vfs,&create_log_table,2));
    create_log_fd=vfs_open(&create_log_table,"C:/System/Logs/create.log",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    CHECK(create_log_fd>=0 && !vfs_log_reserve(&create_log_table,create_log_fd,32768));
    struct acct_db *next=malloc(sizeof(*next)); CHECK(next); *next=s->db;
    next->generation=s->store.high_generation+1;
    uint32_t uid=next->next_uid++;
    struct acct_record *a=&next->records[next->count++];
    *a=(struct acct_record){.uid=uid,.groups=ACCT_STANDARD,.flags=ACCT_ENABLED}; strcpy(a->name,"newbob");
    CHECK(!acct_set_password(s,a,"password1"));
    for(unsigned i=0;i<next->count;i++) if(next->records[i].flags&ACCT_READY_BLANK) {
        next->records[i].flags=(next->records[i].flags&~ACCT_READY_BLANK)|ACCT_BLANK;
        next->flags|=ACCT_AUTO_RETIRED; next->auto_logon_uid=0;
    }
    create_device_write=sys_disk->dev.write; sys_disk->dev.write=create_write;
    pthread_t log; CHECK(!pthread_create(&log,NULL,create_log,NULL));
    int e=acct_store_commit(&s->store,&s->db,next,NULL,0);
    CHECK(!pthread_join(log,NULL) && !create_log_result && create_log_writes==32);
    sys_disk->dev.write=create_device_write;
    printf("native CREATE uid=%u result=%d last_owner_op=%u step=%u\n",uid,e,current_owner_op,s->store.firstboot_step);
    CHECK(!e && atomic_load(&create_writer_checks) && !atomic_load(&create_writer_error)); s->db=*next; free(next);
    char root[64]={0}; struct acct_owner_binding b={0};
    CHECK(!s->store.owner.binding(s->store.owner.ctx,volume_id,uid,root,&b));
    CHECK(!strcmp(root,"/CiukiOS/Users/newbob") && b.uid==uid && b.action!=ACCT_OWNER_RETIRE);
    CHECK(!vfs_close(&create_log_table,create_log_fd)); vfs_table_destroy(&create_log_table);
    acct_server_close(&service_server); unbind_layout();
    printf("PASS native CREATE: enabled Standard user through real ACCOUNT/OWNER/FAT, %u writer preemptions, %u concurrent log writes\n",
           atomic_load(&create_writer_checks),create_log_writes);
}
int __wrap_main(int argc,char **argv);
int __wrap_main(int argc,char **argv)
{
    setvbuf(stdout,0,_IONBF,0); CHECK(argc==2 || (argc==3 &&
        (!strcmp(argv[2],"--executor") || !strcmp(argv[2],"create"))));
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram); controller.state=T_RUNNING; g_current=&controller; proc_init();
    struct process *account; account_thread=role_fixture(CIUKI_SECURITY_ROLE_ACCOUNT,&account); account->actions[SIGCHLD].handler=SIG_IGN;
    layout_mount(argv[1]); test_first_boot();
    if(argc==3 && !strcmp(argv[2],"--executor")) { executor_migration(); goto finished; }
    choose_roots(); retained_and_device();
    parents("/CiukiOS/System"); parents("/CiukiOS/Users");
    move_roots(false);
    if(argc==3) { create_native(); goto finished; }
    /* A malformed/stale plan refuses the entire batch without writes. */
    unsigned writes=sys_disk->writes; struct nl_plan_account bad[OWNER_PROFILES]; memcpy(bad,mappings,sizeof(bad));
    bad[mapping_count-1].uid++; CHECK(native_layout_rebind(&service_table,bad,mapping_count,false)==-EIO && sys_disk->writes==writes);
    memcpy(bad,mappings,sizeof(bad)); strcpy(bad[3].old_root,"/Windows/Profiles/u0000ffff");
    CHECK(native_layout_rebind(&service_table,bad,mapping_count,false)==-EIO && sys_disk->writes==writes);
    memcpy(bad,mappings,sizeof(bad)); memcpy(bad[4].new_root,bad[3].new_root,64);
    CHECK(native_layout_rebind(&service_table,bad,mapping_count,false)==-EINVAL && sys_disk->writes==writes);
    owner_host_alloc_fail=1; CHECK(native_layout_rebind(&service_table,mappings,mapping_count,false)==-ENOMEM && sys_disk->writes==writes);
    CHECK(!owner_host_alloc_fail);
    CHECK(!t_mkdir(0,mappings[0].old_root)); writes=sys_disk->writes;
    CHECK(native_layout_rebind(&service_table,mappings,mapping_count,false)==-EEXIST && sys_disk->writes==writes);
    CHECK(!t_rmdir(0,mappings[0].old_root));
    CHECK(!t_write(0,"/CiukiOS/System/Security/accounts.local.new",0,"pending",7)); writes=sys_disk->writes;
    CHECK(native_layout_rebind(&service_table,mappings,mapping_count,false)==-EBUSY && sys_disk->writes==writes);
    CHECK(!t_remove(0,"/CiukiOS/System/Security/accounts.local.new")); CHECK(!vfs_flush_drive(&service_table,2));
    cut_matrix(false); verify_records(false); service_restart(true,true,false); unbind_layout();
    writes=sys_disk->writes; CHECK(!native_layout_rebind(&service_table,mappings,mapping_count,false) && sys_disk->writes==writes);
    CHECK(!t_rename(0,mappings[4].new_root,"/CiukiOS/Users/retained-test")); CHECK(!t_mkdir(0,mappings[4].new_root)); writes=sys_disk->writes;
    CHECK(native_layout_rebind(&service_table,mappings,mapping_count,false)==-EIO && sys_disk->writes==writes);
    CHECK(!t_rmdir(0,mappings[4].new_root)); CHECK(!t_rename(0,"/CiukiOS/Users/retained-test",mappings[4].new_root));
    damaged_records();
    /* Current trial bytes survive the inverse; no stale ACCOUNT snapshot. */
    CHECK(!t_write(0,"/CiukiOS/Users/CiukiUser/Documents/trial.dat",0,"trial-save",10));
    CHECK(!vfs_flush_drive(&service_table,2)); move_roots(true);
    cut_matrix(true); verify_records(true); service_restart(false,false,false); unbind_layout();
    writes=sys_disk->writes; CHECK(!native_layout_rebind(&service_table,mappings,mapping_count,true) && sys_disk->writes==writes);
    char save[16]={0}; size_t n=0; CHECK(!t_read(0,"/Windows/Profiles/u000003e8/Documents/trial.dat",0,save,sizeof(save),&n) && n==10 && !memcmp(save,"trial-save",10));
finished:
    CHECK(!vfs_flush_drive(&service_table,2)); unmount_image();
    g_current=&controller; stop_collect(account);
    for(unsigned i=0;i<CIUKI_OPEN_MAX;i++) if(proc_supervisor()->fds[i].object) CHECK(!desktop_close(proc_supervisor(),(int32_t)i));
    kfree(supervisor_task); supervisor_task=0; CHECK(!desktop_objects.channels && !desktop_objects.messages);
    CHECK(!pages_used && !heap_blocks && !fs_host_contig_live); free(ram); ram=0;
    printf("PASS native ACCOUNT/OWNER rebind: %u checks\n",checks); return 0;
}
