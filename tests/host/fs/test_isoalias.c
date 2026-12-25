/* fx-isoalias: Win98 examples and boundary cases, through the production
 * basis converter, FAT creation/collision search and read-only name view.
 * Sources/decisions: docs/design/vfs-storage-contract.md, fx-isoalias.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fat.h"
#include "fake.h"
#include <ciuki/fs_ro.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL %u: %s\n",__LINE__,#x); exit(1); } } while (0)
static struct fat_volume fat;
static struct block_cache cache;
static struct fake disk;
static const struct example {
    const char *name, *basis, *alias;
    int lossy;
} examples[]={
    {"lua-5.4.8-tests", "LUA-54  8-T", "LUA-54~1.8-T", 1},
    {"a.b.c", "AB      C  ", "AB~1.C", 1},
    {"foo..bar", "FOO     BAR", "FOO~1.BAR", 1},
    {"...hidden", "HIDDEN     ", "HIDDEN~1", 1},
    {".txt", "TXT        ", "TXT~1", 1},
    {" . .txt", "TXT        ", "TXT~1", 1},
    {".a.b", "A       B  ", "A~1.B", 1},
    {"a file.doc", "AFILE   DOC", "AFILE~1.DOC", 1},
    {"a.txt x", "A       TXT", "A~1.TXT", 1},
    {"a. t x", "A       TX ", "A~1.TX", 1},
    {"ab+cd.txt", "AB_CD   TXT", "AB_CD~1.TXT", 1},
    {"ab,cd.txt", "AB_CD   TXT", "AB_CD~1.TXT", 1},
    {"ab;cd.txt", "AB_CD   TXT", "AB_CD~1.TXT", 1},
    {"ab=cd.txt", "AB_CD   TXT", "AB_CD~1.TXT", 1},
    {"ab[cd.txt", "AB_CD   TXT", "AB_CD~1.TXT", 1},
    {"ab]cd.txt", "AB_CD   TXT", "AB_CD~1.TXT", 1},
    {"primary.long", "PRIMARY LON", "PRIMAR~1.LON", 1},
    {"123456789.txt", "12345678TXT", "123456~1.TXT", 1},
    {"This is a really long filename.123.456.789.txt", "THISISARTXT", "THISIS~1.TXT", 1},
    {"README.TXT", "README  TXT", "README.TXT", 0},
    {"readme.txt", "README  TXT", "README.TXT", 0},
    {"Examples.txt", "EXAMPLESTXT", "EXAMPLES.TXT", 0},
    {"$%'`-@{}", "$%'`-@{}   ", "$%'`-@{}", 0},
    {"~!#()&_^", "~!#()&_^   ", "~!#()&_^", 0},
    {"café.txt", "CAF\x90    TXT", "CAFÉ.TXT", 0},
    {"à.b.c", "\x85" "B      C  ", "àB~1.C", 1},
    /* The creation API rejects trailing spaces/dots and empty/all-dot
     * components. 71A8's standalone basis still handles these inputs. */
    {"name.ext...", "NAME    EXT", NULL, 1},
    {"name...", "NAME       ", NULL, 1},
    {"name.ext. .", "NAME    EXT", NULL, 1},
    {"This is a really long filename.123.456.789.", "THISISAR789", NULL, 1},
    {"name ", "NAME       ", NULL, 1},
    {"...", "_          ", NULL, 1},
    {" . ", "_          ", NULL, 1},
    {"", "_          ", NULL, 1},
    {"a\177b.txt", "A_B     TXT", NULL, 1},
    {"a\001b.txt", "A_B     TXT", NULL, 1},
    {"a?b.txt", "A_B     TXT", NULL, 1},
};

/* A provider with exactly one name and no on-media alias. */
static const char *ro_name;
static int ro_probe(struct block_cache *c,struct blkdev *d,uint64_t l) { (void)c;(void)d;(void)l; return 0; }
static int ro_mount(struct fs_ro_volume *v) { (void)v; return 0; }
static void ro_unmount(struct fs_ro_volume *v) { (void)v; }
static uint32_t ro_generation(struct fs_ro_volume *v) { (void)v; return 1; }
static int ro_metadata(struct fs_ro_volume *v,uint64_t id,struct fs_ro_node *n) {
    (void)v; memset(n,0,sizeof(*n)); n->id=id; n->parent=1;
    if (id==1) n->attr=16; else snprintf(n->name,sizeof(n->name),"%s",ro_name);
    return 0;
}
static int ro_root(struct fs_ro_volume *v,struct fs_ro_node *n) { return ro_metadata(v,1,n); }
static int ro_lookup(struct fs_ro_volume *v,uint64_t dir,const char *name,struct fs_ro_node *n) {
    if (dir!=1 || !path_equal(name,ro_name)) return -FS_ENOENT;
    return ro_metadata(v,2,n);
}
static int ro_next(struct fs_ro_volume *v,uint64_t dir,struct fs_ro_cursor *c,struct fs_ro_node *n) {
    if (dir!=1 || c->opaque[0]++) return -FS_ENOENT;
    return ro_metadata(v,2,n);
}
static int ro_read(struct fs_ro_volume *v,uint64_t id,uint64_t at,void *b,size_t n,size_t *done) {
    (void)v;(void)id;(void)at;(void)b;(void)n; *done=0; return 0;
}
static const struct fs_ro_ops ro_ops={.name="alias-test",.probe=ro_probe,.mount=ro_mount,
    .unmount=ro_unmount,.root=ro_root,.lookup=ro_lookup,.readdir=ro_next,.read=ro_read,
    .metadata=ro_metadata,.generation=ro_generation};

static void table(void) {
    for (unsigned i=0;i<sizeof(examples)/sizeof(examples[0]);i++) {
        const struct example *t=&examples[i]; uint16_t u[256]; unsigned n; uint8_t basis[11];
        CHECK(!path_to_ucs2(t->name,u,256,&n));
        CHECK(fat_alias_basis(u,n,basis)==t->lossy);
        CHECK(strlen(t->basis)==11 && !memcmp(basis,t->basis,11));
        if (!t->alias) { CHECK(path_validate_name(t->name,u,&n)==-FS_EINVAL); continue; }
        char folder[16]; snprintf(folder,sizeof(folder),"T%u",i); struct fat_entry d,e,found;
        CHECK(!fat_create(&fat,fat.root,folder,FAT_ATTR_DIR,&d));
        CHECK(!fat_create(&fat,d.first,t->name,FAT_ATTR_ARCHIVE,&e));
        if (strcmp(e.alias,t->alias)) fprintf(stderr,"%s: expected %s got %s\n",t->name,t->alias,e.alias);
        CHECK(!strcmp(e.alias,t->alias) && !strcmp(e.name,t->name));
        CHECK(!fat_verify_alias(&fat,&e));
        CHECK(!fat_lookup(&fat,d.first,e.alias,&found) && found.index==e.index);
        /* Win98 keeps lowercase in an LFN, never in the NT case bits. */
        CHECK(!fat_commit(&fat)); uint8_t sector[512];
        CHECK(!disk.dev.read(&disk.dev,fat.data_sector+(d.first-2)*fat.spc+e.index/16,1,sector));
        CHECK(!sector[(e.index%16)*32+12]);
        if (strcmp(e.name,e.alias)) CHECK(e.lfn_count>0);
        struct fs_ro_volume ro;
        ro_name=t->name;
        CHECK(!fs_ro_mount(&ro,&ro_ops,&cache,&disk.dev,0,disk.dev.capacity));
        struct fs_ro_node node;
        CHECK(!fs_ro_lookup(&ro,1,t->name,&node));
        if (strcmp(node.alias,t->alias)) fprintf(stderr,"ro %s: expected %s got %s\n",t->name,t->alias,node.alias);
        CHECK(!strcmp(node.alias,t->alias));
        CHECK(!fs_ro_lookup(&ro,1,t->alias,&node) && node.id==2);
        fs_ro_unmount(&ro);
    }
    uint16_t u[]={0xc0,'.','b','.','c'}; uint8_t b[11];
    CHECK(fat_alias_basis_oem(u,5,b,850)==1 && !memcmp(b,"\xb7" "B      C  ",11));
    CHECK(fat_alias_basis(u,5,b)==1 && !memcmp(b,"_B      C  ",11));
    u[0]=0x4e00; CHECK(fat_alias_basis(u,5,b)==-FS_EILSEQ);
    puts("PASS Win98 basis/FAT/read-only table: periods, spaces, invalid SFN chars, empty stem, truncation, case, CP437/850");
}
static void collisions(void) {
    struct fat_entry d,e,gap; CHECK(!fat_create(&fat,fat.root,"Collision",16,&d));
    for (unsigned i=1;i<=101;i++) {
        char name[64],alias[16],digits[8]; snprintf(name,sizeof(name),"longname %u.txt",i);
        snprintf(digits,sizeof(digits),"%u",i);
        snprintf(alias,sizeof(alias),"%.*s~%u.TXT",(int)(7-strlen(digits)),"LONGNAME",i);
        CHECK(!fat_create(&fat,d.first,name,32,&e)); CHECK(!strcmp(e.alias,alias));
        if (i==5) gap=e;
    }
    CHECK(!fat_remove(&fat,&gap,false));
    CHECK(!fat_create(&fat,d.first,"longname gap.txt",32,&e) && !strcmp(e.alias,"LONGNA~5.TXT"));
    CHECK(!fat_create_hint(&fat,d.first,"longname hint.txt",32,999999,&e) && !strcmp(e.alias,"L~999999.TXT"));
    CHECK(!fat_create_hint(&fat,d.first,"longname hint used.txt",32,999999,&e) && !strcmp(e.alias,"LONG~102.TXT"));
    /* Reading a name after the rule change preserves the stored alias. */
    struct fat_entry before=e; CHECK(!fat_commit(&fat)); CHECK(!fat_unmount(&fat));
    cache_invalidate(&cache,&disk.dev,true);
    CHECK(!fat_mount(&fat,&cache,&disk.dev,0,disk.dev.capacity,true));
    CHECK(!fat_lookup(&fat,d.first,before.name,&e) && !strcmp(e.alias,before.alias));
    puts("PASS Win98 numeric tails: ~1..~101, gap reuse, preferred ~999999 and collision, cold reopen");
}
static void rewrite_alias(const struct fat_entry *e,const uint8_t alias[11]) {
    CHECK(!fat_commit(&fat)); CHECK(!fat_unmount(&fat)); cache_invalidate(&cache,&disk.dev,true);
    uint8_t sum=0;
    for (unsigned i=0;i<11;i++) sum=(uint8_t)((sum>>1)|((sum&1)<<7))+alias[i];
    for (uint32_t i=e->lfn_index;i<=e->index;i++) {
        uint8_t sector[512]; uint64_t lba=fat.data_sector+(e->parent-2)*fat.spc+i/16;
        CHECK(!fake_raw_read(&disk,lba,sector)); uint8_t *slot=sector+(i%16)*32;
        if (i==e->index) memcpy(slot,alias,11); else slot[13]=sum;
        CHECK(!fake_raw_write(&disk,lba,sector));
    }
    CHECK(!fat_mount(&fat,&cache,&disk.dev,0,disk.dev.capacity,true));
}
static void copy_aliases(void) {
    struct fat_entry d,e,present,priority,fallback;
    CHECK(!fat_create(&fat,fat.root,"Copy aliases",16,&d));
    for (unsigned i=1;i<20;i++) {
        char name[64]; snprintf(name,sizeof(name),"ciuki-%03u.h.txt",i);
        CHECK(!fat_create(&fat,d.first,name,32,&e));
    }
    CHECK(!fat_create_hint(&fat,d.first,"ciuki-present_abi.h.txt",32,20,&present));
    CHECK(!strcmp(present.alias,"CIUKI~20.TXT"));
    CHECK(!fat_create(&fat,d.first,"ciuki-priority.h.txt",32,&priority));
    CHECK(!strcmp(priority.alias,"CIUKI~21.TXT") && !fat_verify_alias(&fat,&priority));
    CHECK(!fat_remove(&fat,&priority,false));
    CHECK(!fat_create_hint(&fat,d.first,"ciuki-priority.h.txt",32,22,&priority));
    CHECK(!strcmp(priority.alias,"CIUKI~22.TXT") && !fat_verify_alias(&fat,&priority));
    /* A taken source hint must fall back to ~21 and still verify. */
    CHECK(!fat_create_hint(&fat,d.first,"ciuki-copy.h.txt",32,22,&fallback));
    CHECK(!strcmp(fallback.alias,"CIUKI~21.TXT") && !fat_verify_alias(&fat,&fallback));
    unsigned hint;
    CHECK(!fat_alias_hint("ciuki-priority.h.txt","CIUKI~21.TXT",&hint) && hint==21);
    const char *bad[]={"WRONG~22.TXT","CIUKI~22.BIN","CIUKI~0.TXT","CIUKI~01.TXT",
        "CIUKI~22.","CIUKI~22.TXTT","CIUKI+22.TXT",".TXT","", "CIUKI~22.T.X"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) CHECK(fat_alias_hint(priority.name,bad[i],&hint)<0);
    struct fat_entry wrong=priority; snprintf(wrong.alias,sizeof(wrong.alias),"WRONG~22.TXT");
    CHECK(fat_verify_alias(&fat,&wrong)<0);
    wrong=priority; snprintf(wrong.alias,sizeof(wrong.alias),"CIUKI~20.TXT");
    CHECK(fat_verify_alias(&fat,&wrong)<0); /* alias resolves to present */
    rewrite_alias(&priority,(const uint8_t *)"CIUKI~21TXT");
    CHECK(fat_verify_alias(&fat,&fallback)<0); /* duplicate stored SFNs */
    rewrite_alias(&priority,(const uint8_t *)"CIUKI~22TXT");
    CHECK(!fat_verify_alias(&fat,&fallback));
    puts("PASS copy aliases: ~20/~22 gap, taken hint -> ~21, wrong basis/extension/grammar/identity and duplicate rejected");
}
static void stored_alias(void) {
    struct fat_entry d,e; CHECK(!fat_create(&fat,fat.root,"Legacy",16,&d));
    CHECK(!fat_create(&fat,d.first,"lua-5.4.8-tests",16,&e));
    CHECK(!fat_commit(&fat)); CHECK(!fat_unmount(&fat));
    cache_invalidate(&cache,&disk.dev,true);
    /* A valid disk written with the old rule. Change the raw SFN and the
     * owning LFN checksums while unmounted, then mount with the new rule. */
    const uint8_t old[]="LUA-5~1 8-T"; uint8_t sum=0;
    for (unsigned i=0;i<11;i++) sum=(uint8_t)((sum>>1)|((sum&1)<<7))+old[i];
    for (uint32_t i=e.lfn_index;i<=e.index;i++) {
        uint64_t lba=fat.data_sector+(d.first-2)*fat.spc+i/16; uint8_t sector[512];
        CHECK(!fake_raw_read(&disk,lba,sector)); uint8_t *slot=sector+(i%16)*32;
        if (i==e.index) memcpy(slot,old,11); else slot[13]=sum;
        CHECK(!fake_raw_write(&disk,lba,sector));
    }
    CHECK(!fat_mount(&fat,&cache,&disk.dev,0,disk.dev.capacity,true));
    CHECK(!fat_lookup(&fat,d.first,"lua-5.4.8-tests",&e) && !strcmp(e.alias,"LUA-5~1.8-T"));
    CHECK(!fat_lookup(&fat,d.first,"LUA-5~1.8-T",&e));
    puts("PASS pre-existing first-period alias preserved at mount and lookup");
}
static uint32_t parent(const char *path) {
    char copy[FS_PATH_BYTES]; CHECK(strlen(path)<sizeof(copy)); strcpy(copy,path);
    uint32_t dir=fat.root; char *part=copy; if (*part=='/') part++;
    for (char *p=part;*p;p++) if (*p=='/') {
        *p=0; struct fat_entry e; CHECK(!fat_lookup(&fat,dir,part,&e) && (e.attr&16));
        dir=e.first; part=p+1;
    }
    return dir;
}
static void replay(bool hints) {
    char line[FS_PATH_BYTES+80]; unsigned count=0,different=0,inapplicable=0;
    while (fgets(line,sizeof(line),stdin)) {
        char *path=strchr(line,'\t'); CHECK(path); *path++=0;
        char *alias=strchr(path,'\t'); CHECK(alias); *alias++=0;
        alias[strcspn(alias,"\r\n")]=0;
        const char *base=strrchr(path,'/'); CHECK(base); base++;
        unsigned hint=0; bool applicable=!fat_alias_hint(base,alias,&hint);
        if (!applicable) { hint=0; inapplicable++; }
        struct fat_entry e; int err=fat_create_hint(&fat,parent(path),base,line[0]=='D' ? 16 : 32,hints ? hint : 0,&e);
        if (err) { fprintf(stderr,"FAIL manifest %s: err=%d\n",path,err); exit(1); }
        CHECK(!fat_verify_alias(&fat,&e));
        if (strcmp(e.alias,alias)) different++;
        /* In a fresh complete replay every applicable source hint is free.
         * The ordinary replay deliberately permits different numeric tails. */
        if (hints && applicable) CHECK(!strcmp(e.alias,alias));
        count++;
    }
    CHECK(!ferror(stdin) && count);
    printf("PASS real-manifest production FAT aliases: %u records, hints=%u, different=%u, inapplicable=%u\n",count,hints,different,inapplicable);
}
int main(int argc,char **argv) {
    CHECK(argc==2 || argc==3); CHECK(!fake_open(&disk,argv[1]));
    CHECK(!cache_init(&cache,1024*1024)); CHECK(!fat_mount(&fat,&cache,&disk.dev,0,disk.dev.capacity,true));
    if (argc==3) replay(!strcmp(argv[2],"--replay-hints")); else { table(); collisions(); copy_aliases(); stored_alias(); }
    CHECK(!fat_unmount(&fat)); cache_destroy(&cache); fake_close(&disk);
    printf("PASS isoalias: %u checks\n",checks); return 0;
}
