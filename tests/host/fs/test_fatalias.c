/* fx-fatalias: production transactions, on-media names and replacement cuts.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fat.h"
#include "fake.h"
#include "scan.h"
#include "native_layout.h"
#include "vfs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct fat_volume volume;
static struct block_cache cache;
static struct fake disk;
static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL %u: %s\n",__LINE__,#x); exit(1); } } while (0)
#define OK(x) CHECK((x)==0)
static int enter(void *ctx) { (void)ctx; return 0; }
static void leave(void *ctx) { (void)ctx; }
static int tx(struct fat_transaction_args a) {
    const struct fat_transaction_guard guard={.enter=enter,.leave=leave,.retire=leave};
    a.sequence=volume.mutation_sequence;
    int e=fat_transaction_run(&volume,&a,&guard);
    CHECK(!volume.transactions && !cache.reserved_bytes);
    return e;
}
static void mount_volume(void) {
    OK(cache_init(&cache,2*1024*1024));
    OK(fat_mount(&volume,&cache,&disk.dev,0,disk.dev.capacity,true));
    CHECK(!volume.readonly);
}
static struct fat_entry create(uint32_t dir,const char *name,uint8_t attr) {
    struct fat_entry e;
    int error=tx((struct fat_transaction_args){.op=FAT_TX_CREATE,.directory=dir,.name=name,.attr=attr,.entry=&e});
    if (error) fprintf(stderr,"create %s parent=%u error=%d readonly=%d reason=%s\n",name,dir,error,volume.readonly,volume.readonly_reason);
    OK(error);
    return e;
}
static uint32_t folder(const char *name) { return create(volume.root,name,FAT_ATTR_DIR).first; }
static void check_name(uint32_t dir,const char *name,const char *alias,unsigned count) {
    struct fat_entry e,a;
    OK(fat_lookup(&volume,dir,name,&e)); OK(fat_lookup(&volume,dir,alias,&a));
    CHECK(!strcmp(e.name,name) && !strcmp(e.alias,alias));
    CHECK(e.index==a.index && e.lfn_count==count && e.index==e.lfn_index+count);
    OK(fat_commit(&volume));
    /* All test folders fit in their first cluster. Inspect the owning raw
     * entry independently of FAT's name decoder, including unused NT bits. */
    CHECK(dir>=2 && e.index<volume.spc*16u);
    uint8_t sector[512];
    OK(fake_raw_read(&disk,volume.data_sector+(uint64_t)(dir-2)*volume.spc+e.index/16,sector));
    uint8_t *raw=sector+(e.index%16)*32;
    CHECK(raw[0]!=0xe5 && raw[11]!=15 && raw[12]==0);
}
static int replace(struct fat_entry *source,struct fat_entry *target,uint32_t dir,const char *name,bool retain) {
    return tx((struct fat_transaction_args){.op=FAT_TX_RENAME_REPLACE,.entry=source,
        .replacement=target,.directory=dir,.name=name,.flag=retain});
}
static void creation(void) {
    const char *names[]={"README.TXT","Readme.txt","readme.txt"};
    for (unsigned i=0;i<3;i++) {
        char dir[8]; snprintf(dir,sizeof(dir),"CASE%u",i); uint32_t parent=folder(dir);
        (void)create(parent,names[i],FAT_ATTR_ARCHIVE);
        check_name(parent,names[i],"README.TXT",i ? 1 : 0);
        struct fat_entry e;
        CHECK(tx((struct fat_transaction_args){.op=FAT_TX_CREATE,.directory=parent,.name="readme.TXT",.entry=&e})==-FS_EEXIST);
    }
    /* All CP437 lowercase characters without a simple uppercase mapping,
     * including sharp s whose full uppercase expands to two characters. */
    const uint16_t uncased_lower[]={0x00df,0x00aa,0x00ba,0x207f};
    for (unsigned i=0;i<sizeof(uncased_lower)/sizeof(*uncased_lower);i++) {
        uint16_t units[]={uncased_lower[i],'.','T','X','T'}; char name[16],folder_name[8];
        OK(path_from_ucs2(units,5,name,sizeof(name))); CHECK(path_cp437(units[0])>=128);
        CHECK(path_upper(units[0])==units[0]);
        snprintf(folder_name,sizeof(folder_name),"LOW%u",i); uint32_t dir=folder(folder_name);
        struct fat_entry e=create(dir,name,0); check_name(dir,name,name,1);
        units[4]='Z'; OK(path_from_ucs2(units,5,name,sizeof(name)));
        OK(tx((struct fat_transaction_args){.op=FAT_TX_RENAME,.entry=&e,.directory=dir,.name=name}));
        check_name(dir,name,name,1);
        struct fat_entry tmp=create(dir,"TEMP.TMP",0);
        OK(replace(&tmp,&e,dir,name,false)); check_name(dir,name,name,1);
    }
    /* High OEM bytes require an LFN even for uppercase and nonletters,
     * in either the basename or extension. Keep the untailed short alias. */
    const char *extended[]={"CAFÉ.TXT","café.txt","à.TXT","A.É","─.TXT","\xc2\xa0.TXT"};
    const char *aliases[]={"CAFÉ.TXT","CAFÉ.TXT","à.TXT","A.É","─.TXT","\xc2\xa0.TXT"};
    for (unsigned i=0;i<sizeof(extended)/sizeof(*extended);i++) {
        char name[8]; snprintf(name,sizeof(name),"EXT%u",i); uint32_t dir=folder(name);
        struct fat_entry e=create(dir,extended[i],0);
        check_name(dir,extended[i],aliases[i],1);
        if (i==2) {
            OK(tx((struct fat_transaction_args){.op=FAT_TX_RENAME,.entry=&e,.directory=dir,.name="à.BIN"}));
            check_name(dir,"à.BIN","à.BIN",1);
        }
        if (i==0) {
            OK(tx((struct fat_transaction_args){.op=FAT_TX_RENAME,.entry=&e,.directory=dir,.name="CAFÉ.BIN"}));
            check_name(dir,"CAFÉ.BIN","CAFÉ.BIN",1);
            struct fat_entry tmp=create(dir,"TEMP.TMP",0);
            OK(replace(&tmp,&e,dir,extended[i],false)); check_name(dir,extended[i],aliases[i],1);
        }
    }
    uint32_t dir=folder("DIRS");
    (void)create(dir,"UPPER",FAT_ATTR_DIR); check_name(dir,"UPPER","UPPER",0);
    (void)create(dir,"Mixed",FAT_ATTR_DIR); check_name(dir,"Mixed","MIXED",1);
    dir=folder("COLLIDE"); (void)create(dir,"LONGNAME.TXT",0);
    struct fat_entry e=create(dir,"longname first.txt",0);
    CHECK(!strcmp(e.alias,"LONGNA~1.TXT"));
    e=create(dir,"longname second.txt",0); CHECK(!strcmp(e.alias,"LONGNA~2.TXT"));
    puts("PASS create: uppercase SFN only; mixed/lower LFN, directory parity, EEXIST and real collisions");
}
static void replacements(void) {
    const char *names[]={"CIUKILOG.ZIP","CiukiLog.zip","ciukilog.zip"};
    for (unsigned i=0;i<3;i++) {
        char dir[8]; snprintf(dir,sizeof(dir),"REPL%u",i); uint32_t parent=folder(dir);
        struct fat_entry old=create(parent,"CIUKILOG.ZIP",0),tmp=create(parent,"CIUK1234.TMP",0);
        size_t done; OK(fat_write(&volume,&old,0,"old",3,&done)); CHECK(done==3);
        OK(fat_write(&volume,&tmp,0,"new",3,&done)); CHECK(done==3);
        OK(replace(&tmp,&old,parent,names[i],i==2));
        check_name(parent,names[i],"CIUKILOG.ZIP",i ? 1 : 0);
        CHECK(old.index==UINT32_MAX);
        if (i==2) { char bytes[3]; OK(fat_read(&volume,&old,0,bytes,3,&done)); CHECK(done==3 && !memcmp(bytes,"old",3)); OK(fat_remove(&volume,&old,false)); }
        struct fat_entry e; CHECK(fat_lookup(&volume,parent,"CIUK1234.TMP",&e)==-FS_ENOENT);
        char bytes[3]; OK(fat_read(&volume,&tmp,0,bytes,3,&done)); CHECK(done==3 && !memcmp(bytes,"new",3));
        uint32_t cursor=0; unsigned entries=0; int r;
        while (!(r=fat_next(&volume,parent,&cursor,&e))) if (strcmp(e.name,".") && strcmp(e.name,"..")) entries++;
        CHECK(r==-FS_ENOENT && entries==1);
    }
    uint32_t dir=folder("TAILS");
    struct fat_entry old=create(dir,"longname first.txt",0),tmp=create(dir,"longname second.txt",0);
    (void)create(dir,"longname third.txt",0);
    OK(replace(&tmp,&old,dir,"longname first.txt",false));
    check_name(dir,"longname first.txt","LONGNA~1.TXT",2);
    check_name(dir,"longname third.txt","LONGNA~3.TXT",2);
    /* Source as well as target is ignored: source held ~1, target held ~2. */
    old=create(dir,"longname fourth.txt",0); CHECK(!strcmp(old.alias,"LONGNA~2.TXT"));
    OK(replace(&tmp,&old,dir,"longname fourth.txt",false));
    check_name(dir,"longname fourth.txt","LONGNA~1.TXT",2);
    puts("PASS rename-replace: collector roundtrip, requested case, retained old data, both ignored identities and surviving collisions");
}
static void renames(void) {
    uint32_t grow=folder("GROW");
    struct fat_entry fresh=create(grow,"README.TXT",0),dot,parent_entry;
    CHECK(fresh.index==2 && !fresh.lfn_count);
    size_t done; OK(fat_write(&volume,&fresh,0,"grow",4,&done)); CHECK(done==4);
    uint32_t first=fresh.first;
    OK(tx((struct fat_transaction_args){.op=FAT_TX_RENAME,.entry=&fresh,.directory=grow,.name="Readme.txt"}));
    CHECK(fresh.index!=2 && fresh.first==first); check_name(grow,"Readme.txt","README.TXT",1);
    OK(fat_lookup(&volume,grow,".",&dot)); OK(fat_lookup(&volume,grow,"..",&parent_entry));
    CHECK(dot.first==grow && !parent_entry.first);
    char bytes[4]; OK(fat_read(&volume,&fresh,0,bytes,4,&done)); CHECK(done==4 && !memcmp(bytes,"grow",4));
    uint32_t cursor=0; unsigned owners=0; int error;
    while (!(error=fat_next(&volume,grow,&cursor,&dot))) if (strcmp(dot.name,".") && strcmp(dot.name,"..")) owners++;
    CHECK(error==-FS_ENOENT && owners==1);
    uint32_t a=folder("MOVEA"),b=folder("MOVEB");
    struct fat_entry e=create(a,"Mixed.txt",0);
    OK(tx((struct fat_transaction_args){.op=FAT_TX_RENAME,.entry=&e,.directory=a,.name="UPPER.TXT"}));
    check_name(a,"UPPER.TXT","UPPER.TXT",0);
    OK(tx((struct fat_transaction_args){.op=FAT_TX_RENAME,.entry=&e,.directory=b,.name="Mixed.txt"}));
    check_name(b,"Mixed.txt","MIXED.TXT",1);
    OK(replace(&e,0,a,"BACK.TXT",false)); check_name(a,"BACK.TXT","BACK.TXT",0);
    /* The unrelated destination has the same short-entry index as source.
     * Its alias must still block ~1 (parent is part of the identity). */
    uint32_t c=folder("MOVEC"),d=folder("MOVED");
    e=create(c,"longname source.txt",0);
    struct fat_entry blocker=create(d,"longname blocker.txt",0);
    CHECK(e.index==blocker.index);
    OK(replace(&e,0,d,"longname moved.txt",false));
    check_name(d,"longname moved.txt","LONGNA~2.TXT",2);
    struct fat_entry child=create(c,"CHILD",FAT_ATTR_DIR),old=create(d,"TARGET",FAT_ATTR_DIR);
    OK(replace(&child,&old,d,"TARGET",false)); check_name(d,"TARGET","TARGET",0);
    struct fat_entry dotdot; OK(fat_lookup(&volume,child.first,"..",&dotdot)); CHECK(dotdot.first==d);
    puts("PASS rename: same/cross folder, LFN shrink/grow, relocation, parent-qualified exclusions and moved-directory '..'");
}
static void imported(void) {
    struct fat_entry e;
    OK(fat_lookup(&volume,volume.root,"CIUKILOG.ZIP",&e)); CHECK(!e.lfn_count && !strcmp(e.alias,"CIUKILOG.ZIP"));
    OK(fat_lookup(&volume,volume.root,"Legacy document.zip",&e));
    CHECK(e.lfn_count && strchr(e.alias,'~'));
    char alias[40]; snprintf(alias,sizeof(alias),"%s",e.alias);
    uint32_t legacy=folder("OLDSTYLE");
    struct fat_entry redundant=create(legacy,"CiukiLog.zip",0);
    CHECK(redundant.lfn_count==1);
    OK(fat_unmount(&volume)); cache_destroy(&cache); mount_volume();
    OK(fat_lookup(&volume,volume.root,"Legacy document.zip",&e)); CHECK(!strcmp(e.alias,alias));
    OK(fat_unmount(&volume)); cache_destroy(&cache);
    /* Reproduce the old writer's redundant uppercase LFN and numeric alias.
     * Existing on-media bytes must remain readable without normalization. */
    const uint8_t offsets[]={1,3,5,7,9,14,16,18,20,22,24,28,30};
    const char *name="CIUKILOG.ZIP"; const uint8_t old_alias[]="CIUKIL~1ZIP";
    uint8_t sum=0; for (unsigned i=0;i<11;i++) sum=(uint8_t)((sum>>1)|((sum&1)<<7))+old_alias[i];
    for (unsigned i=0;i<2;i++) {
        uint32_t index=redundant.lfn_index+i; uint8_t sector[512];
        uint64_t lba=volume.data_sector+(uint64_t)(legacy-2)*volume.spc+index/16;
        OK(fake_raw_read(&disk,lba,sector)); uint8_t *raw=sector+(index%16)*32;
        if (i) memcpy(raw,old_alias,11);
        else { raw[13]=sum; for (unsigned k=0;k<13;k++) fs_wr16(raw+offsets[k],k<12 ? (uint8_t)name[k] : 0); }
        OK(fake_raw_write(&disk,lba,sector));
    }
    mount_volume(); OK(fat_lookup(&volume,legacy,name,&e));
    CHECK(!strcmp(e.name,name) && !strcmp(e.alias,"CIUKIL~1.ZIP") && e.lfn_count==1);
    OK(fat_lookup(&volume,legacy,"CIUKIL~1.ZIP",&e)); CHECK(!strcmp(e.name,name));
    puts("PASS imported volume: mtools SFN/LFN and old redundant uppercase LFN/~1 alias survive cold reopen");
}
static void layout_plans(void) {
    if (volume.type!=32) return;
    uint32_t dir=folder("LAYOUT");
    struct fat_entry imported_dir,source;
    OK(fat_lookup(&volume,volume.root,"IMPORT",&imported_dir));
    OK(fat_lookup(&volume,imported_dir.first,"legacy.txt",&source));
    CHECK(!source.lfn_count && !strcmp(source.name,"legacy.txt"));
    const char *names[]={"UPPER.TXT","Mixed.txt","lower.txt"};
    for (unsigned i=0;i<3;i++) {
        uint8_t *plan=calloc(1,NL_INTENT_BYTES); CHECK(plan);
        unsigned writes=disk.writes;
        OK(fat_layout_relocation(&volume,&source,dir,names[i],plan));
        OK(fat_layout_validate(&volume,plan)); CHECK(disk.writes==writes);
        unsigned owners=0,lfns=0; uint8_t *old=0,*dest=0;
        for (unsigned p=0;p<fs_rd32(plan+76);p++) {
            uint8_t *patch=plan+512+p*1120;
            for (unsigned b=0;b<512;b+=32) {
                if (!(patch[16+b/8]&(1u<<(b%8)))) continue;
                uint8_t *before=patch+96+b,*after=patch+608+b;
                if (before[0] && before[0]!=0xe5 && after[0]==0xe5 && before[11]!=15) old=before;
                if (!after[0] || after[0]==0xe5) continue;
                if (after[11]==15) lfns++;
                else { owners++; dest=after; }
            }
        }
        CHECK(owners==1 && lfns==(i ? 1u : 0u) && old && dest);
        CHECK(old[12]==24 && dest[12]==0);
        CHECK(!memcmp(dest,i==0 ? "UPPER   TXT" : i==1 ? "MIXED   TXT" : "LOWER   TXT",11));
        /* Previously written relocation records that retained the imported
         * case bits still validate; new records may only clear them. */
        dest[12]=old[12]; OK(fat_layout_validate(&volume,plan));
        dest[12]=8; CHECK(fat_layout_validate(&volume,plan)==-FS_EUCLEAN);
        free(plan);
    }
    puts("PASS FAT32 journal relocation plans: exact slot masks, uppercase/mixed/lower, imported NT bits cleared, old records accepted, no writes during planning");
}
struct cut_case {
    uint32_t from,to,first;
    unsigned kind;
    const char *source_name,*old_name,*new_name;
    bool rename_only,directory;
};
static int cut_operation(const struct cut_case *c) {
    struct fat_entry source,target;
    OK(fat_lookup(&volume,c->from,c->source_name,&source));
    if (!c->rename_only) OK(fat_lookup(&volume,c->to,c->old_name,&target));
    int e=c->rename_only ? tx((struct fat_transaction_args){.op=FAT_TX_RENAME,.entry=&source,.directory=c->to,.name=c->new_name}) :
        replace(&source,&target,c->to,c->new_name,false);
    if (!e && c->kind>=5) CHECK(source.index!=18);
    return e ? e : fat_commit(&volume);
}
static void cut_namespace(const struct cut_case *c) {
    struct fat_entry target,source,e; unsigned owners=0; int error;
    int dest=fat_lookup(&volume,c->to,c->new_name,&target);
    int src=fat_lookup(&volume,c->from,c->source_name,&source);
    CHECK(!dest || dest==-FS_ENOENT); CHECK(!src || src==-FS_ENOENT);
    /* A missing destination always requires the complete original source.
     * An old replacement at the destination also requires that source. */
    if (dest || target.first!=c->first) CHECK(!src && source.first==c->first);
    else if (c->from!=c->to || !path_equal(c->source_name,c->new_name)) CHECK(src==-FS_ENOENT);
    for (unsigned d=0;d<(c->from==c->to ? 1u : 2u);d++) {
        uint32_t dir=d ? c->to : c->from,cursor=0;
        while (!(error=fat_next(&volume,dir,&cursor,&e))) {
            if (e.first!=c->first || !strcmp(e.name,".") || !strcmp(e.name,"..")) continue;
            owners++;
            CHECK((dir==c->from && !strcmp(e.name,c->source_name)) || (dir==c->to && !strcmp(e.name,c->new_name)));
            if (!c->directory) {
                char data[3]; size_t done; OK(fat_read(&volume,&e,0,data,3,&done)); CHECK(done==3 && !memcmp(data,"new",3));
            } else {
                struct fat_entry up; OK(fat_lookup(&volume,e.first,"..",&up)); CHECK(up.first==dir);
            }
        }
        CHECK(error==-FS_ENOENT);
    }
    CHECK(owners==1); /* Never neither, never two names for the same chain. */
}
static unsigned runtime_publications;
static void namespace_publication(void *ctx,uint64_t group,enum fat_publication_stage stage,char event,int error) {
    (void)group; (void)stage; (void)error;
    if (event=='G') { runtime_publications++; cut_namespace(ctx); }
}
static void restore_crash(const struct fake_sector *saved,unsigned count) {
    fake_power_loss(&disk);
    for (unsigned i=0;i<disk.undo_count;i++) {
        /* Recovery can touch additional FAT/flag sectors: those were still
         * baseline bytes in the captured crash state. No image copy. */
        const struct fake_sector *s=i<count ? &saved[i] : &disk.undo[i];
        OK(fake_raw_write(&disk,s->lba,s->data));
    }
    disk.events=disk.writes=disk.flushes=disk.flush_calls=0;
}
static unsigned replay_cuts(const struct cut_case *c) {
    unsigned count=disk.undo_count;
    struct fake_sector *saved=calloc(count,sizeof(*saved)); CHECK(saved);
    for (unsigned i=0;i<count;i++) {
        saved[i].lba=disk.undo[i].lba; OK(fake_raw_read(&disk,saved[i].lba,saved[i].data));
    }
    disk.events=0; mount_volume(); cut_namespace(c); unsigned events=disk.events;
    cache_destroy(&cache);
    for (unsigned cut=1;cut<=events;cut++) {
        restore_crash(saved,count); disk.cut_at=cut; OK(cache_init(&cache,2*1024*1024));
        int error=fat_mount(&volume,&cache,&disk.dev,0,disk.dev.capacity,true);
        CHECK(disk.cut && (error<0 || volume.readonly));
        fat_discard_pending(&volume); cache_destroy(&cache); fake_power_loss(&disk);
        mount_volume(); cut_namespace(c);
        for (unsigned copy=0;copy<2;copy++) {
            struct scan_result s=independent_scan(disk.fd,copy); CHECK(!s.lost && !s.divergent && !s.corrupt && !s.crosslinks);
        }
        cache_destroy(&cache);
    }
    restore_crash(saved,count); free(saved); return events;
}
static void deferred_namespace(const struct cut_case *c,bool damaged) {
    static struct vfs space;
    static struct vfs_table table;
    for (unsigned background=0;background<2;background++) {
        unsigned writes=disk.writes,flushes=disk.flushes;
        OK(cache_init(&cache,2*1024*1024));
        OK(fat_prepare_removable(&volume,&cache,&disk.dev,0,disk.dev.capacity)); volume.preparing=false;
        CHECK(volume.defrag_find && volume.layout_probe_pending);
        if (background) {
            int e; do { e=fat_layout_probe_step(&volume,3); } while (!e);
            CHECK(e==1 && !volume.layout_probe_pending && volume.defrag_find);
        }
        vfs_init(&space); OK(vfs_attach(&space,2,&volume)); OK(vfs_table_init(&space,&table,2));
        /* Enumerate the 255-character case rather than passing a complete
         * path longer than VFS's independent 260-character path limit. */
        char path[32]; snprintf(path,sizeof(path),"C:/CUT%u%c%s",c->kind,c->from==c->to ? 'A' : 'B',background ? "/*" : "");
        struct fat_entry e;
        for (unsigned repeat=0;repeat<2;repeat++) {
            struct vfs_find find;
            int error=background ? vfs_find_first(&table,path,FAT_ATTR_DIR|VFS_FIND_LFN,&find,&e) : vfs_stat(&table,path,&e);
            if (background && !damaged) while (!error && e.first!=c->first) error=vfs_find_next(&table,&find,&e);
            if (damaged) {
                if (error!=-FS_EIO || !volume.defrag_find)
                    fprintf(stderr,"deferred damaged background=%u repeat=%u error=%d find=%d layout=%d mounted=%d\n",
                        background,repeat,error,volume.defrag_find,volume.layout_probe_pending,volume.mounted);
                CHECK(error==-FS_EIO && volume.defrag_find);
            }
            else { OK(error); CHECK(e.first==(background ? c->first : c->to) && !volume.defrag_find); cut_namespace(c); }
        }
        vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
        CHECK(disk.writes==writes && disk.flushes==flushes);
    }
}
static void damaged_log(const struct cut_case *c,uint64_t sector) {
    uint8_t saved[512],bad[512]; OK(fake_raw_read(&disk,sector,saved)); memcpy(bad,saved,512); bad[400]^=1;
    OK(fake_raw_write(&disk,sector,bad)); unsigned writes=disk.writes;
    OK(cache_init(&cache,2*1024*1024));
    CHECK(fat_mount(&volume,&cache,&disk.dev,0,disk.dev.capacity,false)==-FS_EIO);
    CHECK(disk.writes==writes); fat_discard_pending(&volume); cache_destroy(&cache);
    deferred_namespace(c,true);
    OK(fake_raw_write(&disk,sector,saved));
}
static void pad(uint32_t dir,unsigned count) {
    static unsigned serial;
    for (unsigned i=0;i<count;i++) { char name[16]; snprintf(name,sizeof(name),"PAD%u",serial++); (void)create(dir,name,0); }
}
static bool early_cancelled;
static bool early_cancel(void *arg) { (void)arg; return early_cancelled; }
static void early_visible(void *ctx,const struct fat_entry *entry) {
    (*(unsigned *)ctx)++; CHECK(entry->first!=0);
}
static void early_publication(void *ctx,uint64_t group,enum fat_publication_stage stage,char event,int error) {
    (void)ctx; (void)group; (void)error;
    if (event=='G' && stage==FAT_P_RENAME) early_cancelled=true;
}
static void early_transaction(void) {
    uint32_t dir=folder("EARLY"); pad(dir,13);
    struct fat_entry source=create(dir,"Longname original document alpha.txt",0);
    CHECK(source.lfn_index==15 && source.index==18);
    size_t done; OK(fat_write(&volume,&source,0,"new",3,&done)); CHECK(done==3);
    OK(fat_commit(&volume));
    struct cut_case c={.from=dir,.to=dir,.first=source.first,.rename_only=true,
        .source_name="Longname original document alpha.txt",.new_name="Longname modified document omega.txt"};
    volume.publication_observer=early_publication;
    struct vfs_request request={.cancelled=early_cancel}; struct fs_request_scope scope;
    early_cancelled=false; fs_request_enter(&scope,&request);
    unsigned visible=0;
    int e=tx((struct fat_transaction_args){.op=FAT_TX_RENAME,.directory=dir,.entry=&source,.name=c.new_name,
        .visible=early_visible,.visible_ctx=&visible});
    fs_request_leave(&scope); volume.publication_observer=0;
    CHECK(e==-VFS_ECANCELLED && early_cancelled && volume.readonly && volume.defrag_redo_count==2 && visible==1);
    early_cancelled=false; cut_namespace(&c);
    CHECK(!strcmp(source.name,c.new_name)); /* guarded visibility updates the caller too */
    struct fat_entry ent; OK(fat_lookup(&volume,dir,c.new_name,&ent)); CHECK(!strcmp(ent.name,c.new_name));
    CHECK(fat_prepare_unmount(&volume)==-FS_EROFS && !volume.defrag_redo_count);
    volume.writable_session=false; OK(fat_unmount(&volume)); cache_destroy(&cache);
    mount_volume(); cut_namespace(&c); OK(fat_lookup(&volume,dir,c.new_name,&ent));
    CHECK(!strcmp(ent.name,c.new_name) && !volume.defrag_redo_count);
    puts("PASS physical transaction cancellation: retained source overlay, guarded identity, unmount replay and same cold endpoint");
}
static void cuts(void) {
    /* Exercise first-time log provisioning, not only a preallocated journal. */
    struct fat_entry log; OK(fat_lookup(&volume,volume.root,"CIUKIDF.LOG",&log)); OK(fat_remove(&volume,&log,false));
    unsigned trials=0,replays=0,max_redo=0;
    for (unsigned kind=0;kind<8;kind++) {
        char folder_name[8],long_source[256],long_target[256];
        snprintf(folder_name,sizeof(folder_name),"CUT%uA",kind); uint32_t a=folder(folder_name),b=a;
        if (kind==1 || kind==4) { snprintf(folder_name,sizeof(folder_name),"CUT%uB",kind); b=folder(folder_name); }
        struct cut_case c={.from=a,.to=b,.kind=kind,.source_name="CIUK5678.TMP",.old_name="CIUKILOG.ZIP",.new_name="CIUKILOG.ZIP"};
        if (kind==3) { c.rename_only=true; c.source_name="README.TXT"; c.new_name="Readme.txt"; }
        if (kind==4) {
            memset(long_source,'a',255); long_source[255]=0; memset(long_target,'b',255); long_target[255]=0;
            c.source_name=long_source; c.old_name=c.new_name=long_target; c.directory=true; pad(a,13); pad(b,13);
        }
        /* These all used the in-place branch. Slots 15..18 cross a
         * sector, and the same-alias case can decode a valid hybrid LFN.
         * Also cover retiring a longer prefix and growing into a deleted
         * prefix that moves the first LFN slot across the boundary. */
        struct fat_entry prefix={0};
        if (kind>=5) {
            c.rename_only=true;
            c.source_name=kind==7 ? "Longname original.txt" : "Longname original document alpha.txt";
            c.new_name=kind==6 ? "UPPER.TXT" : "Longname modified document omega.txt";
            pad(a,13);
            if (kind==7) prefix=create(a,"PREFIX",0);
        }
        struct fat_entry target={0};
        if (!c.rename_only) target=create(b,c.old_name,c.directory ? FAT_ATTR_DIR : 0);
        if (kind==1) pad(b,12); /* Destination LFN straddles a sector. */
        if (kind==2) pad(a,13); /* Source and target owners occupy different sectors. */
        if (kind==4) pad(b,27); /* Ten distinct source/target/destination/.. sectors. */
        struct fat_entry source=create(a,c.source_name,c.directory ? FAT_ATTR_DIR : 0); c.first=source.first;
        if (kind>=5) {
            CHECK(source.index==18 && source.lfn_index==(kind==7 ? 16u : 15u));
            if (kind==7) { CHECK(prefix.index==15); OK(fat_remove(&volume,&prefix,false)); }
        }
        size_t done;
        if (!c.directory) {
            if (!c.rename_only) OK(fat_write(&volume,&target,0,"old",3,&done));
            OK(fat_write(&volume,&source,0,"new",3,&done)); c.first=source.first;
        }
        if (kind==3) pad(a,13); /* Block growth in front and force multi-sector relocation. */
        OK(fat_unmount(&volume)); cache_destroy(&cache); disk.undo_enabled=true;
        for (unsigned spelling=0;spelling<(kind<3 ? 2u : 1u);spelling++) for (unsigned mode=0;mode<4;mode++) {
            bool replayed=false;
            if (kind<3) c.new_name=spelling ? "CiukiLog.zip" : "CIUKILOG.ZIP";
            fake_reset(&disk); disk.reorder=mode!=0; disk.cut_mode=mode-1;
            mount_volume(); volume.publication_observer=namespace_publication; volume.publication_ctx=&c;
            OK(cut_operation(&c)); unsigned events=disk.events; CHECK(events>0);
            cache_destroy(&cache); fake_reset(&disk);
            for (unsigned cut=1;cut<=events;cut++) {
                mount_volume(); unsigned before=disk.events;
                if (cut<=before) { cache_destroy(&cache); fake_reset(&disk); continue; }
                disk.cut_at=cut; int error=cut_operation(&c); CHECK(error<0 && disk.cut);
                fat_discard_pending(&volume); cache_destroy(&cache); fake_power_loss(&disk);
                /* Read-only recovery overlays the committed namespace without
                 * modifying the medium, even if raw owner sectors disagree. */
                unsigned writes=disk.writes; OK(cache_init(&cache,2*1024*1024));
                OK(fat_mount(&volume,&cache,&disk.dev,0,disk.dev.capacity,false));
                CHECK(disk.writes==writes); cut_namespace(&c);
                bool committed=volume.defrag_redo_count!=0;
                if (volume.defrag_redo_count>max_redo) max_redo=volume.defrag_redo_count;
                uint64_t header=0,payload=0;
                bool damage=committed && !replayed && kind==4 && !spelling && !mode;
                if (damage) {
                    struct fat_entry journal; OK(fat_lookup(&volume,volume.root,"CIUKIDF.LOG",&journal));
                    OK(fat_layout_file_sector(&volume,&journal,0,&header)); OK(fat_layout_file_sector(&volume,&journal,512,&payload));
                }
                fat_discard_pending(&volume); cache_destroy(&cache);
                if (damage) { damaged_log(&c,header); damaged_log(&c,payload); }
                if (committed && !replayed) { deferred_namespace(&c,false); replays+=replay_cuts(&c); replayed=true; }
                mount_volume(); cut_namespace(&c);
                for (unsigned copy=0;copy<2;copy++) {
                    struct scan_result s=independent_scan(disk.fd,copy);
                    CHECK(!s.lost && !s.divergent && !s.corrupt && !s.crosslinks);
                }
                cache_destroy(&cache); fake_reset(&disk); trials++;
            }
            /* Growing from slot 16 can relocate wholly inside sector 1;
             * the other two spanning cases must exercise durable redo. */
            if (kind==5 || kind==6) CHECK(replayed);
        }
        disk.undo_enabled=false; disk.reorder=false; mount_volume();
    }
    CHECK(max_redo==10 && replays>0 && runtime_publications>0);
    printf("PASS FAT%u replacement/relocation/spanning-in-place crash cuts: %u, replay cuts: %u, max images: %u, runtime publications: %u; every cut checks source payload, exactly one owner, RO replay no writes, both FATs clean after recovery\n",volume.type,trials,replays,max_redo,runtime_publications);
}
int main(int argc,char **argv) {
    CHECK(argc==2); OK(fake_open(&disk,argv[1])); mount_volume();
    imported(); creation(); replacements(); renames(); layout_plans(); early_transaction(); cuts();
    OK(fat_unmount(&volume)); cache_destroy(&cache); fake_close(&disk);
    printf("PASS fatalias: %u checks\n",checks); return 0;
}
