/* fx-dosc host fixture for tests/host/test_dos_desktop_c.py: writes a desktop
 * DOS Box C: journal (namespace 0) with the production dos_save.c, so the
 * host replay in scripts/test/dos_games.py is checked against the kernel's
 * own format. Every sector that differs between two images of the private
 * disk becomes a record, in commits of 64 records, then the orderly seal;
 * an optional LBA adds one uncommitted record after it (a forced end).
 * Usage: journal_writer BASE AFTER SHA256 OUT [TAIL_LBA|lazy-before|lazy-after]
 * lazy-before/after capture the journal frontiers around a periodic flush;
 * production scheduling is tested by dosvm_test, without a guest or sleep.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../src/kernel/vm/dos_save.h"
#include <stdio.h>
#include <stdlib.h>
static FILE *out;
static int file_read(void *arg,uint32_t at,void *buf,unsigned n)
{ (void)arg; return fseek(out,(long)at,SEEK_SET) || fread(buf,1,n,out)!=n ? -FS_EIO : 0; }
static int file_write(void *arg,uint32_t at,const void *buf,unsigned n)
{ (void)arg; return fseek(out,(long)at,SEEK_SET) || fwrite(buf,1,n,out)!=n ? -FS_EIO : 0; }
static int file_flush(void *arg) { (void)arg; return fflush(out) ? -FS_EIO : 0; }
static int file_resize(void *arg,uint32_t n) { (void)arg; (void)n; return -FS_EIO; } /* a fresh journal never shrinks */
int main(int argc,char **argv)
{
    if (argc!=5 && argc!=6) return 2;
    bool before=argc==6 && !strcmp(argv[5],"lazy-before");
    bool after_flush=argc==6 && !strcmp(argv[5],"lazy-after");
    FILE *base=fopen(argv[1],"rb"),*after=fopen(argv[2],"rb");
    out=fopen(argv[4],"w+b");
    if (!base || !after || !out || strlen(argv[3])!=64) return 2;
    struct dos_save_identity id={.game=DOS_SAVE_DESKTOP,.kernel=2}; memcpy(id.base,argv[3],65);
    static struct dos_save s; struct dos_save_io io={file_read,file_write,file_flush,file_resize,0};
    if (dos_save_open(&s,&io,&id,0) || s.quota!=DOS_SAVE_DESKTOP_QUOTA) return 3;
    uint8_t a[512],b[512]; unsigned writes=0;
    for (uint32_t lba=0;lba<DOS_SAVE_SECTORS;lba++) {
        size_t na=fread(a,1,512,base),nb=fread(b,1,512,after);
        if (!na && !nb) break;
        memset(a+na,0,512-na); memset(b+nb,0,512-nb);
        if (!memcmp(a,b,512)) continue;
        if (dos_save_write(&s,lba,b)) return 4;
        if (++writes%64==0 && !before && !after_flush && dos_save_commit(&s,false)) return 5;
    }
    if (!before && dos_save_commit(&s,!after_flush)) return 6;
    if (argc==6 && !before && !after_flush) { memset(b,0xee,512); if (dos_save_write(&s,(uint32_t)strtoul(argv[5],0,0),b)) return 7; }
    printf("journal rows=%u bytes=%u writes=%u\n",s.rows,s.end,writes);
    dos_save_release(&s);
    fclose(base); fclose(after);
    return fclose(out) ? 8 : 0;
}
