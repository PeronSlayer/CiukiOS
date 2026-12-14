/* fx-fatrace: the directory states a FAT name change publishes (and a crash
 * between its publications leaves), decoded by fat_lookup and fat_next with
 * strict names on and off. Each layout is written as raw slots into one
 * directory cluster of a fresh FAT12 image, then the volume is mounted.
 * - Long-name slots that own nothing (followed by a free slot, the end, or
 *   another long name) are skipped, never EILSEQ: create and unlink
 *   publish them on the way (fat.c publish_names, unlink_entry).
 * - Damaged long-name slots directly before a live short entry are still
 *   EILSEQ under strict names and the alias otherwise (real damage).
 * - A step whose cursor falls inside an entry created after the cursor was
 *   issued skips that entry (POSIX readdir may omit an entry added during
 *   the listing); an unchanged directory resumes exactly.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fat.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define SECTORS 2880u
#define SPC 8u
static struct fat_volume volume;
static struct block_cache cache;
static uint8_t disk[SECTORS*512];
static int rd(struct blkdev *d,uint64_t lba,uint32_t n,void *out) { assert(!blkdev_range(d,lba,n)); memcpy(out,disk+lba*512,n*512); return 0; }
static int wr(struct blkdev *d,uint64_t lba,uint32_t n,const void *in) { assert(!blkdev_range(d,lba,n)); memcpy(disk+lba*512,in,n*512); return 0; }
static int flush(struct blkdev *d) { (void)d; return 0; }
static struct blkdev dev={.read=rd,.write=wr,.flush=flush,.capacity=SECTORS,
    .sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED};
static uint32_t dir_first, data_sector;
static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#x); return 1; } } while (0)
static void format(void) {
    memset(disk,0,sizeof(disk)); disk[0]=0xeb; disk[1]=0x3c; disk[2]=0x90;
    memcpy(disk+3,"CIUKIOS ",8);
    fs_wr16(disk+11,512); disk[13]=SPC; fs_wr16(disk+14,1); disk[16]=2;
    fs_wr16(disk+17,224); fs_wr16(disk+19,SECTORS); disk[21]=0xf0;
    fs_wr16(disk+22,9); fs_wr16(disk+24,18); fs_wr16(disk+26,2); disk[38]=0x29;
    memcpy(disk+43,"NO NAME    ",11); memcpy(disk+54,"FAT12   ",8); fs_wr16(disk+510,0xaa55);
    for (unsigned f=0;f<2;f++) { uint8_t *fat=disk+(1+f*9)*512; fat[0]=0xf0; fat[1]=fat[2]=0xff; }
}
static void mount(void) { assert(!cache_init(&cache,256u*1024u) && !fat_mount(&volume,&cache,&dev,0,SECTORS,true)); }
static void unmount(void) { assert(!fat_unmount(&volume)); cache_destroy(&cache); }
static uint8_t *slot(uint32_t index) { assert(index<SPC*16u); return disk+((uint64_t)data_sector+(dir_first-2)*SPC)*512+index*32; }
static uint8_t sum11(const uint8_t *s) { uint8_t x=0; for (unsigned i=0;i<11;i++) x=(uint8_t)((x>>1)|((x&1)<<7))+s[i]; return x; }
static const uint8_t offsets[13]={1,3,5,7,9,14,16,18,20,22,24,28,30};
/* The long name LFN (ASCII) and its short entry ALIAS at INDEX: returns the
 * short entry's index. */
static uint32_t put(uint32_t index,const char *lfn,const char alias[12]) {
    unsigned n=(unsigned)strlen(lfn), count=(n+12)/13; uint8_t sum=sum11((const uint8_t *)alias);
    for (unsigned j=0;j<count;j++) {
        uint8_t *b=slot(index+j); unsigned ord=count-j; memset(b,0,32);
        b[0]=(uint8_t)(ord|(j ? 0 : 64)); b[11]=15; b[13]=sum;
        for (unsigned k=0;k<13;k++) { unsigned pos=(ord-1)*13+k; fs_wr16(b+offsets[k],pos<n ? (uint8_t)lfn[pos] : pos==n ? 0 : 0xffff); }
    }
    uint8_t *b=slot(index+count); memset(b,0,32); memcpy(b,alias,11); b[11]=FAT_ATTR_ARCHIVE;
    return index+count;
}
static void plain(uint32_t index,const char alias[12]) { uint8_t *b=slot(index); memset(b,0,32); memcpy(b,alias,11); b[11]=FAT_ATTR_ARCHIVE; }
static void dead(uint32_t index) { slot(index)[0]=0xe5; }
/* Begin a layout: the directory keeps '.' and '..' (slots 0-1). */
static void begin(void) { unmount(); for (uint32_t i=2;i<SPC*16u;i++) memset(slot(i),0,32); }
static int lookup(bool strict,const char *name,struct fat_entry *e) { volume.strict_names=strict; return fat_lookup(&volume,dir_first,name,e); }
static int next(bool strict,uint32_t *cursor,struct fat_entry *e) { volume.strict_names=strict; return fat_next(&volume,dir_first,cursor,e); }
/* The names a full listing returns (".", ".." skipped), joined by '|'. */
static int listing(bool strict,char *out,size_t cap) {
    uint32_t cursor=0; struct fat_entry e; int r; out[0]=0;
    while (!(r=next(strict,&cursor,&e))) {
        if (!strcmp(e.name,".") || !strcmp(e.name,"..")) continue;
        size_t at=strlen(out); snprintf(out+at,cap-at,"%s%s",at ? "|" : "",e.name);
    }
    return r==-FS_ENOENT ? 0 : r;
}
int main(void) {
    format(); mount();
    struct fat_entry d,e; assert(!fat_create(&volume,0,"Settings",FAT_ATTR_DIR,&d) && !fat_commit(&volume));
    dir_first=d.first; data_sector=volume.data_sector; assert(volume.spc==SPC);
    char list[512];
    /* 1. unlink between its publications: the short entry is free, the long
     * name still there (and a crash there leaves it so). */
    begin(); uint32_t at=put(2,"desktop settings.cfg","DESKTO~1CFG");
    uint32_t gone=put(at+1,"start-menu-rec-0001.seed.g20-44","START-~1G20"); dead(gone);
    put(gone+1,"stable long name 1.cfg","STABLE~1CFG");
    mount();
    for (int s=0;s<2;s++) {
        CHECK(lookup(s,"start-menu-disk-tools.seed",&e)==-FS_ENOENT);
        CHECK(!lookup(s,"stable long name 1.cfg",&e) && !strcmp(e.name,"stable long name 1.cfg"));
        CHECK(lookup(s,"START-~1.G20",&e)==-FS_ENOENT);
        CHECK(!listing(s,list,sizeof(list)) && !strcmp(list,"desktop settings.cfg|stable long name 1.cfg"));
    }
    CHECK(volume.lfn_orphans>0);
    /* 2. create between its publications: the long name, then the end. */
    begin(); at=put(2,"desktop settings.cfg","DESKTO~1CFG");
    at=put(at+1,"start-menu-disk-tools.seed","START-~1SEE"); memset(slot(at),0,32);
    mount();
    for (int s=0;s<2;s++) {
        CHECK(lookup(s,"start-menu-disk-tools.seed",&e)==-FS_ENOENT);
        CHECK(!lookup(s,"desktop settings.cfg",&e));
        CHECK(!listing(s,list,sizeof(list)) && !strcmp(list,"desktop settings.cfg"));
    }
    /* 3. owner-less slots of every shape: a long name cut by another long
     * name, a run without its first slot, one at the directory's end. */
    begin(); at=put(2,"first entry name.cfg","FIRSTE~1CFG");
    put(at+1,"cut by another long name.txt","CUTBYA~1TXT"); /* slots at+1..at+3, short at at+4 */
    at=put(at+3,"second entry name.cfg","SECOND~1CFG"); /* overwrites the cut name's last slot and short entry */
    uint32_t frag=put(at+1,"fragment without first slot.txt","FRAGME~1TXT");
    dead(at+1); dead(frag); /* first slot and short entry gone: ordinals 2,1 remain */
    at=put(frag+1,"third entry name.cfg","THIRDE~1CFG");
    uint32_t tail=put(at+1,"tail long name at the end.txt","TAILLO~1TXT"); memset(slot(tail),0,32);
    mount();
    for (int s=0;s<2;s++) {
        CHECK(lookup(s,"missing.seed",&e)==-FS_ENOENT);
        CHECK(!listing(s,list,sizeof(list)) && !strcmp(list,"first entry name.cfg|second entry name.cfg|third entry name.cfg"));
    }
    /* 4. damage bound to a live entry: a checksum mismatch (the old
     * two-publication same-folder rename showed it) and a long name without
     * its first slot right before its short entry: never the alias under
     * strict names; the alias otherwise. */
    begin(); at=put(2,"checksum victim long.txt","CHECKS~1TXT");
    for (uint32_t i=2;i<at;i++) slot(i)[13]^=0x5a;
    put(at+1,"after the victim.cfg","AFTERT~1CFG");
    mount();
    CHECK(lookup(true,"missing.seed",&e)==-FS_EILSEQ);
    CHECK(lookup(true,"CHECKS~1.TXT",&e)==-FS_EILSEQ);
    CHECK(!lookup(false,"CHECKS~1.TXT",&e) && !strcmp(e.name,"CHECKS~1.TXT"));
    begin(); at=put(2,"three slot long name entry.txt","THREES~1TXT"); dead(2);
    mount();
    CHECK(lookup(true,"missing.seed",&e)==-FS_EILSEQ);
    CHECK(!lookup(false,"THREES~1.TXT",&e) && !strcmp(e.name,"THREES~1.TXT"));
    /* 5. readdir resumes: P ends at slot 4, the cursor is 5. Unchanged, the
     * step returns Q; then P and Q are removed and N created across the
     * cursor (its ordinal 1 slot, then its short entry, at the cursor). */
    begin(); uint32_t p=put(2,"previous entry.cfg","PREVIO~1CFG"); assert(p==4);
    uint32_t q=put(5,"queued entry.cfg","QUEUED~1CFG"); put(q+1,"remaining entry.cfg","REMAIN~1CFG");
    mount();
    for (int s=0;s<2;s++) { uint32_t c=p+1; CHECK(!next(s,&c,&e) && !strcmp(e.name,"queued entry.cfg") && c==q+1); }
    begin(); for (uint32_t i=2;i<=q;i++) dead(i);
    uint32_t n=put(3,"new entry across the cursor.cfg","NEWENT~1CFG"); assert(n==6); /* slots 3-5 long name, 6 short */
    put(q+1,"remaining entry.cfg","REMAIN~1CFG");
    mount();
    for (int s=0;s<2;s++) {
        uint32_t c=p+1; CHECK(!next(s,&c,&e) && !strcmp(e.name,"remaining entry.cfg"));
        CHECK(!lookup(s,"new entry across the cursor.cfg",&e) && e.index==n); /* a whole walk still finds it */
    }
    begin(); for (uint32_t i=2;i<=q;i++) dead(i);
    n=put(3,"entry ends at it.cfg","ENTRYE~1CFG"); assert(n==5); /* short entry at the cursor */
    put(q+1,"remaining entry.cfg","REMAIN~1CFG");
    mount();
    for (int s=0;s<2;s++) { uint32_t c=p+1; CHECK(!next(s,&c,&e) && !strcmp(e.name,"remaining entry.cfg")); }
    /* An entry without a long name at the cursor, behind an unrelated
     * owner-less slot: not skipped; under strict names that slot is damage
     * bound to it, as for a walk from the start. */
    begin(); put(2,"zz","ZZ         "); plain(3,"PLAIN   TXT"); /* "zz"'s only long-name slot, then PLAIN.TXT */
    put(4,"remaining entry.cfg","REMAIN~1CFG");
    mount();
    { uint32_t c=3; CHECK(next(true,&c,&e)==-FS_EILSEQ); c=3; CHECK(!next(false,&c,&e) && !strcmp(e.name,"PLAIN.TXT")); }
    CHECK(lookup(true,"missing",&e)==-FS_EILSEQ);
    /* 6. short names only: every step starts behind a short entry. */
    begin(); plain(2,"ALPHA   TXT"); plain(3,"BETA    TXT"); plain(4,"GAMMA   TXT");
    mount();
    for (int s=0;s<2;s++) CHECK(!listing(s,list,sizeof(list)) && !strcmp(list,"ALPHA.TXT|BETA.TXT|GAMMA.TXT"));
    unmount();
    assert(!fs_host_contig_live && !blk_request_pool_host_cleanup());
    printf("PASS fx-fatrace lfn states: checks=%u\n",checks);
    return 0;
}
