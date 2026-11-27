/* Included by the production channel fixture. Only disk/account-evidence
 * boundaries are fake; all OWNER storage operations use real FAT/VFS. */
#include "../fs/fake.h"
#include "../../../src/kernel/fs/owner_vfs.h"
static void real_mkdir(struct vfs_table *t,const char *name)
{ int e=vfs_mkdir(t,name,0); CHECK(!e || e==-EEXIST); }
static void real_file(struct vfs_table *t,const char *name,const void *data,size_t bytes)
{
    int fd=vfs_open(t,name,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_ALL,0); CHECK(fd>=0);
    size_t n=0; CHECK(!vfs_write(t,fd,data,bytes,&n) && n==bytes); CHECK(!vfs_commit(t,fd)); CHECK(!vfs_close(t,fd));
}
static void real_metadata(struct vfs_table *t,const char *path)
{
    struct fat_entry entry; CHECK(!vfs_stat(t,path,&entry));
    struct fat_times times={.create_date=0x2821,.create_time=0x1234,.create_tenths=42,
        .access_date=0x2822,.write_date=0x2823,.write_time=0x2345};
    CHECK(!vfs_times(t,path,&times)); CHECK(!vfs_attrib(t,path,(entry.attr&FAT_ATTR_DIR)|FAT_ATTR_HIDDEN));
    CHECK(!vfs_flush_drive(t,t->drive));
}
static void real_mutable_owners(struct vfs_table *table,struct owner_store *s,struct owner_backend *io)
{
    struct owner_record profile; CHECK(!owner_profile(s,1000,&profile));
    char path[128]; ksnprintf(path,sizeof(path),"C:%s",profile.binding.path); real_metadata(table,path);
    CHECK(!io->verify(io->ctx,&profile));
    real_file(table,"C:/System/Security/Staging/root-file","before",6);
    struct fat_entry entry; CHECK(!vfs_stat(table,"C:/System/Security/Staging/root-file",&entry));
    uint8_t proof[32]; owner_object_proof(table->vfs->volumes[2],&entry,proof);
    struct owner_record root; CHECK(!owner_root_reserve(s,&alice,"/mutable-root.txt",proof,&root));
    CHECK(!vfs_rename(table,"C:/System/Security/Staging/root-file","C:/mutable-root.txt"));
    CHECK(!vfs_stat(table,"C:/mutable-root.txt",&entry)); owner_object_proof(table->vfs->volumes[2],&entry,proof);
    CHECK(!owner_root_finish(s,root.binding.key,proof,false)); CHECK(!owner_label(s,root.binding.locator,&root));
    uint32_t old_first=entry.first;
    int fd=vfs_open(table,"C:/mutable-root.txt",VFS_WRITE,VFS_DENY_ALL,0); CHECK(fd>=0);
    CHECK(!vfs_truncate(table,fd,0)); CHECK(!vfs_close(table,fd));
    CHECK(!vfs_stat(table,"C:/mutable-root.txt",&entry) && !entry.first && old_first);
    CHECK(!io->verify(io->ctx,&root));
    static const char payload[4096]="rewritten";
    real_file(table,"C:/mutable-root.txt",payload,sizeof(payload)); real_metadata(table,"C:/mutable-root.txt");
    CHECK(!io->verify(io->ctx,&root));
    /* Rename changes a regular file's slot; the existing owner transaction
     * publishes its new evidence, without changing key, uid or generation. */
    CHECK(!owner_root_change(s,&alice,root.binding.key,"/renamed-owner-root.txt",root.proof));
    CHECK(!vfs_rename(table,"C:/mutable-root.txt","C:/renamed-owner-root.txt"));
    CHECK(!vfs_stat(table,"C:/renamed-owner-root.txt",&entry)); owner_object_proof(table->vfs->volumes[2],&entry,proof);
    CHECK(!owner_root_finish(s,root.binding.key,proof,false)); CHECK(!owner_label(s,root.binding.locator,&root));
    CHECK(!io->verify(io->ctx,&root)); CHECK(root.binding.uid==alice.credential.uid);
}
/* fx-ownerlivelock: smoke 2026-11-16, first-boot RESERVE refused with
 * EAGAIN forever because unrelated C: writes (boot log, settings) landed
 * during every seconds-long tree hash. The probe runs inside the digest
 * after each hashed file, with nothing held, as another task would. */
extern void (*owner_vfs_digest_probe)(struct vfs_table *,unsigned drive);
static unsigned unrelated_writes, unrelated_queued, rogue_passes, rogue_turn;
/* A well-behaved writer elsewhere on C: (outside the digested tree). Like
 * every FAT-mutating operation it needs the drive's writer turn; while
 * another task holds the turn it is queued, so it publishes nothing. */
static void unrelated_writer(struct vfs_table *t,unsigned drive)
{
    if(t->vfs->turn_depth[drive]) { unrelated_queued++; return; }
    char line[32]; int n=ksnprintf(line,sizeof(line),"boot log %u\n",unrelated_writes++);
    real_file(t,"C:/System/bootlog.txt",line,(size_t)n);
}
/* A mutator that ignores the turn (none is known): the digest must stay
 * bounded and refuse with EAGAIN instead of hashing an unstable tree. */
static void rogue_writer(struct vfs_table *t,unsigned drive)
{ rogue_passes++; if(t->vfs->turn_depth[drive]) rogue_turn++; t->vfs->volumes[drive]->mutation_sequence++; }
static void busy_volume_protocol(struct owner_store *s,struct owner_vfs *backend,struct owner_fake *evidence,struct vfs_table *table)
{
    uint8_t reply[OWNER_REPLY_MAX];
    owner_vfs_digest_probe=rogue_writer; rogue_passes=rogue_turn=0;
    CHECK(call(s,&evidence->request,OWNER_RESERVE,reply)==-EAGAIN);
    CHECK(rogue_passes==4 && rogue_turn==3 && !table->vfs->turn_depth[2]);
    CHECK(s->ready && !s->active && !backend->sealed_g && !s->transaction_high);
    owner_vfs_digest_probe=unrelated_writer; unrelated_writes=unrelated_queued=0;
    CHECK(!call(s,&evidence->request,OWNER_RESERVE,reply)); CHECK(backend->sealed_g==1);
    CHECK(!call(s,&evidence->request,OWNER_PREPARE,reply));
    CHECK(unrelated_writes>=2 && unrelated_queued>=2 && !table->vfs->turn_depth[2]);
    printf("H02 busy volume: RESERVE/PREPARE complete under concurrent C: writes (writes=%u queued=%u), non-turn mutator bounded EAGAIN PASS\n",
           unrelated_writes,unrelated_queued);
}
static void test_owner_real_vfs_case(const char *image,unsigned count,bool imported,bool busy)
{
    struct fake *disk=calloc(1,sizeof(*disk)); struct block_cache *cache=calloc(1,sizeof(*cache));
    struct vfs *v=calloc(1,sizeof(*v)); struct vfs_table *table=calloc(1,sizeof(*table)); struct fat_volume *volume=calloc(1,sizeof(*volume));
    struct owner_store *s=calloc(1,sizeof(*s)); struct owner_vfs *backend=calloc(1,sizeof(*backend)); CHECK(disk && cache && v && table && volume && s && backend);
    CHECK(!fake_open(disk,image)); disk->undo_enabled=true; CHECK(!cache_init(cache,0)); vfs_init(v);
    CHECK(!fat_mount(volume,cache,&disk->dev,0,disk->dev.capacity,true)); CHECK(!vfs_attach(v,2,volume)); CHECK(!vfs_table_init(v,table,2));
    const char *dirs[]={"C:/System","C:/System/Security","C:/System/Security/Owner","C:/System/Security/Staging",
        "C:/System/Security/Staging/g0000000000000001","C:/Windows","C:/Windows/Profiles"};
    for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) real_mkdir(table,dirs[i]);
    struct owner_fake evidence={0}; memset(evidence.account_digest,7,32); make_batch(&evidence,count,1,imported);
    for(unsigned i=0;i<count;i++) {
        char stage[128],file[160]; uint32_t uid=evidence.request.bindings[i].uid;
        ksnprintf(stage,sizeof(stage),"C:/System/Security/Staging/g0000000000000001/p%08x",uid); real_mkdir(table,stage);
        ksnprintf(file,sizeof(file),"%s/data.txt",stage); real_file(table,file,"owner fixture",13);
        if(imported && i>=2) {
            ksnprintf(file,sizeof(file),"C:%s",evidence.request.bindings[i].path); real_mkdir(table,file);
            ksnprintf(file,sizeof(file),"C:%s/data.txt",evidence.request.bindings[i].path); real_file(table,file,"owner fixture",13);
        }
        uint8_t digest[32]; CHECK(!owner_vfs_tree_digest(table,stage,digest)); memcpy(evidence.manifest.data+64+256*i+208,digest,32);
    }
    sha256(evidence.manifest.data,evidence.manifest.bytes,evidence.request.manifest_digest);
    real_file(table,"C:/System/Security/Staging/g0000000000000001/manifest",evidence.manifest.data,evidence.manifest.bytes);
    struct owner_account_evidence account={&evidence,account_intent,account_now,checkpoint_marker,import_map}; struct owner_backend io;
    CHECK(!owner_vfs_backend(backend,table,31,&account,&io)); CHECK(!owner_open(s,&io,owner_sid,31,true));
    CHECK(owner_root_occupied(s,31,evidence.request.bindings[2].path)==(imported?1:0));
    if(imported) { evidence.bad_map=1; uint8_t denied[OWNER_REPLY_MAX]; CHECK(call(s,&evidence.request,OWNER_RESERVE,denied)==-EACCES && !s->key_high); evidence.bad_map=0; }
    uint8_t reply[OWNER_REPLY_MAX];
    if(busy) busy_volume_protocol(s,backend,&evidence,table);
    else { CHECK(!call(s,&evidence.request,OWNER_RESERVE,reply)); CHECK(backend->sealed_g==1); }
    CHECK(owner_vfs_reserved(backend,"/Windows/Profiles")); CHECK(owner_vfs_reserved(backend,"/System/Security/Staging/g0000000000000001/manifest"));
    CHECK(!owner_vfs_reserved(backend,"/System/Security/accounts.db.new")); CHECK(!owner_vfs_reserved(backend,"/Systematic"));
    CHECK(!call(s,&evidence.request,OWNER_PREPARE,reply));
    evidence.intent=1; CHECK(!call(s,&evidence.request,OWNER_COMMIT,reply)); CHECK(!backend->sealed_g && s->profile_count==count);
    if(busy) { CHECK(unrelated_writes>=3 && !table->vfs->turn_depth[2]); owner_vfs_digest_probe=0; }
    for(unsigned i=0;i<count;i++) { char path[128]; ksnprintf(path,sizeof(path),"C:%s/data.txt",evidence.request.bindings[i].path); struct fat_entry entry; CHECK(!vfs_stat(table,path,&entry) && entry.size==13); }
    CHECK(!owner_security_bind(s)); struct owner_record record; CHECK(!owner_profile(s,1000,&record));
    struct ciuki_security_profile descriptor={.version=1,.size=112,.uid=1000,.volume_id_lo=31,
        .owner_key_lo=(uint32_t)record.binding.key,.owner_generation_lo=(uint32_t)record.binding.generation};
    memcpy(descriptor.path,record.binding.path,64); descriptor.path_bytes=(uint32_t)strlen(descriptor.path)+1;
    CHECK(!security_owner_verify(&descriptor)); descriptor.owner_key_lo++; CHECK(security_owner_verify(&descriptor)==-EIO);
    real_mutable_owners(table,s,&io);
    owner_close(s); CHECK(!owner_vfs_backend(backend,table,31,&account,&io)); CHECK(!owner_open(s,&io,owner_sid,31,false));
    CHECK(s->profile_count==count && s->generation==1 && s->root_count==1); CHECK(!call(s,&evidence.request,OWNER_STATUS,reply) && fs_rd32(reply+8)==OWNER_COMMITTED);
    CHECK(!s->roots[0].retired && !s->roots[0].pending && s->roots[0].binding.uid==alice.credential.uid);
    puts("H02 review 1 real FAT: profile metadata, creator-file truncate/rewrite/metadata/rename, coherent owner-store reload PASS");
    owner_close(s);
    /* A coherent store cannot be rebound to a replacement profile directory. */
    char original[128]; ksnprintf(original,sizeof(original),"C:%s",evidence.request.bindings[2].path);
    CHECK(!vfs_rename(table,original,"C:/Windows/Profiles/old-root")); real_mkdir(table,original);
    CHECK(owner_open(s,&io,owner_sid,31,false)==-EIO); owner_close(s);
    fake_destroy(&evidence); vfs_table_destroy(table); CHECK(!vfs_detach(v,2)); vfs_destroy(v); cache_destroy(cache); fake_reset(disk); fake_close(disk);
    free(s); free(backend); free(volume); free(table); free(v); free(cache); free(disk);
    printf("H02 real FAT OWNER: %u%s bindings, destination manifest/tree, snapshot/barriers, mount reload, PROFILE and replacement rejection PASS\n",count,imported?" (16 imports + builtins)":"");
}
static void test_owner_real_vfs(const char *image)
{ test_owner_real_vfs_case(image,3,false,false); test_owner_real_vfs_case(image,18,true,false); test_owner_real_vfs_case(image,3,false,true); }
