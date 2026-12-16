/* fx-fatalias: production transactions, on-media names and replacement cuts.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fat.h"
#include "fake.h"
#include "scan.h"
#include "native_layout.h"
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
    OK(tx((struct fat_transaction_args){.op=FAT_TX_CREATE,.directory=dir,.name=name,.attr=attr,.entry=&e}));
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
    const char *extended[]={"CAFÉ.TXT","café.txt","à.TXT"};
    const char *aliases[]={"CAFÉ.TXT","CAFÉ.TXT","à.TXT"};
    for (unsigned i=0;i<3;i++) {
        char name[8]; snprintf(name,sizeof(name),"EXT%u",i); uint32_t dir=folder(name);
        struct fat_entry e=create(dir,extended[i],0);
        check_name(dir,extended[i],aliases[i],i ? 1 : 0);
        if (i==2) {
            OK(tx((struct fat_transaction_args){.op=FAT_TX_RENAME,.entry=&e,.directory=dir,.name="à.BIN"}));
            check_name(dir,"à.BIN","à.BIN",1);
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
static int cut_operation(uint32_t dir,const char *name) {
    mount_volume(); struct fat_entry old,tmp;
    OK(fat_lookup(&volume,dir,"CIUKILOG.ZIP",&old)); OK(fat_lookup(&volume,dir,"CIUK5678.TMP",&tmp));
    int e=replace(&tmp,&old,dir,name,false);
    if (!e) e=fat_commit(&volume);
    cache_destroy(&cache); return e;
}
static void cuts(void) {
    uint32_t dir=folder("CUTS"); struct fat_entry old=create(dir,"CIUKILOG.ZIP",0),tmp=create(dir,"CIUK5678.TMP",0);
    size_t done; OK(fat_write(&volume,&old,0,"old",3,&done)); OK(fat_write(&volume,&tmp,0,"new",3,&done));
    OK(fat_unmount(&volume)); cache_destroy(&cache);
    disk.undo_enabled=true; unsigned trials=0;
    const char *names[]={"CIUKILOG.ZIP","CiukiLog.zip"};
    for (unsigned spelling=0;spelling<2;spelling++) for (unsigned mode=0;mode<4;mode++) {
        fake_reset(&disk); disk.reorder=mode!=0; disk.cut_mode=mode-1;
        OK(cut_operation(dir,names[spelling])); unsigned events=disk.events; CHECK(events>0);
        fake_reset(&disk);
        for (unsigned cut=1;cut<=events;cut++) {
            /* Mount is part of the baseline event count, but arm only after
             * mount to allow the usual mount recovery assertions. */
            mount_volume(); struct fat_entry target,source;
            OK(fat_lookup(&volume,dir,"CIUKILOG.ZIP",&target)); OK(fat_lookup(&volume,dir,"CIUK5678.TMP",&source));
            unsigned before=disk.events;
            if (cut<=before) { cache_destroy(&cache); fake_reset(&disk); continue; }
            disk.cut_at=cut;
            int error=replace(&source,&target,dir,names[spelling],false);
            if (!error) error=fat_commit(&volume);
            CHECK(error<0 && disk.cut);
            cache_destroy(&cache); fake_power_loss(&disk);
            for (unsigned copy=0;copy<2;copy++) {
                struct scan_result s=independent_scan(disk.fd,copy); CHECK(!s.crosslinks && !s.corrupt);
            }
            mount_volume();
            struct scan_result s=independent_scan(disk.fd,0); CHECK(!s.lost && !s.divergent && !s.corrupt && !s.crosslinks);
            struct fat_entry e; int r=fat_lookup(&volume,dir,"CIUKILOG.ZIP",&e);
            if (!r) {
                CHECK(!strcmp(e.alias,"CIUKILOG.ZIP"));
                CHECK(!strcmp(e.name,"CIUKILOG.ZIP") || !strcmp(e.name,names[spelling]));
                CHECK(e.lfn_count==(!strcmp(e.name,"CIUKILOG.ZIP") ? 0u : 1u));
                char data[3]; OK(fat_read(&volume,&e,0,data,3,&done)); CHECK(done==3 && (!memcmp(data,"old",3) || !memcmp(data,"new",3)));
            } else CHECK(r==-FS_ENOENT); /* existing tombstone crash frontier */
            cache_destroy(&cache); fake_reset(&disk); trials++;
        }
    }
    disk.undo_enabled=false; disk.reorder=false; mount_volume();
    printf("PASS FAT%u replacement crash cuts: %u, uppercase/mixed, four persistence modes, both FATs crosslinks=0 corrupt=0; recovery lost=0\n",volume.type,trials);
}
int main(int argc,char **argv) {
    CHECK(argc==2); OK(fake_open(&disk,argv[1])); mount_volume();
    imported(); creation(); replacements(); renames(); layout_plans(); cuts();
    OK(fat_unmount(&volume)); cache_destroy(&cache); fake_close(&disk);
    printf("PASS fatalias: %u checks\n",checks); return 0;
}
