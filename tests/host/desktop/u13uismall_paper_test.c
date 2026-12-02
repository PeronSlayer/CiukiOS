/* Exercise the production spool with a changing session's regional paper.
 * No host locale installation or target H1 adapter is needed. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"
#undef CIUKI_USER_METRIC
static int metric;
#define CIUKI_USER_METRIC() metric
#include <sys/stat.h>
#include <errno.h>
#include <string.h>
static int deny_config;
static int paper_mkdir(const char *path,mode_t mode)
{
    if(deny_config && strstr(path,"/config.lock")){errno=EACCES;return -1;}
    return mkdir(path,mode);
}
#define mkdir paper_mkdir
#include "../../../apps/libprint/print.c"
#undef mkdir
#include <assert.h>
int main(void)
{
    char root[]="/tmp/ciuki-paper-XXXXXX";assert(mkdtemp(root));
    struct cp_config c;
    assert(!cp_init(root));
    assert(!cp_config_load(root,&c) && c.printers[0].page.width==612);
    assert(c.printers[0].present&CP_PAPER_AUTO);
    metric=1;
    assert(!cp_config_load(root,&c) && c.printers[0].page.width==595 && c.printers[0].page.height==842);
    c.printers[0].page.left=42;c.printers[0].page.copies=2;
    assert(!cp_printer_update(root,0,&c.printers[0]));
    metric=0;
    assert(!cp_config_load(root,&c) && c.printers[0].page.width==612 && c.printers[0].page.left==42 && c.printers[0].page.copies==2);
    /* Explicit Letter, including choosing the already displayed size. */
    c.printers[0].present&=~CP_PAPER_AUTO;
    assert(!cp_printer_update(root,0,&c.printers[0]));metric=1;
    assert(!cp_config_load(root,&c) && c.printers[0].page.width==612);
    unsigned id;assert(!cp_add_printer(root,"Automatic A4","/dev/lpt0",CP_TEXT,&id));
    assert(!cp_config_load(root,&c) && c.printers[id].page.width==595);
    /* A changed dimension is explicit even for callers predating the flag. */
    c.printers[id].page.width=612;c.printers[id].page.height=1008;
    assert(!cp_printer_update(root,id,&c.printers[id]));metric=0;
    assert(!cp_config_load(root,&c) && c.printers[id].page.height==1008);
    assert(!(c.printers[id].present&CP_PAPER_AUTO));
    /* Raw version-1 records reproduce printers created before provenance. */
    c.printers[0].present=CP_PRESENT;c.printers[0].page.width=612;c.printers[0].page.height=792;
    c.printers[id].present=CP_PRESENT;c.printers[id].page.width=612;c.printers[id].page.height=1008;
    char record[512];snprintf(record,sizeof(record),"%s/printers",root);
    assert(!save_record(record,&c,sizeof(c)));metric=1;
    deny_config=1;
    assert(!cp_config_load(root,&c) && c.printers[0].page.width==595);
    struct cp_config original;assert(!read_record(record,&original,sizeof(original)));
    assert(original.printers[0].present==CP_PRESENT); /* no write permission */
    deny_config=0;
    assert(!cp_config_load(root,&c));
    assert(c.printers[0].page.width==595 && c.printers[0].page.height==842);
    assert(c.printers[0].present==(CP_PRESENT|CP_PAPER_AUTO|CP_PAPER_KNOWN));
    assert(c.printers[0].page.left==42 && c.printers[0].page.copies==2);
    assert(c.printers[id].page.height==1008 && c.printers[id].present==(CP_PRESENT|CP_PAPER_KNOWN));
    struct cp_config disk;assert(!read_record(record,&disk,sizeof(disk)));
    assert(!memcmp(&c,&disk,sizeof(c))); /* migration really persisted */
    c.printers[0].present&=~CP_PAPER_AUTO;c.printers[0].page.width=612;c.printers[0].page.height=792;
    assert(!cp_printer_update(root,0,&c.printers[0]));
    assert(!cp_config_load(root,&c) && c.printers[0].page.width==612);
    assert(c.printers[0].present==(CP_PRESENT|CP_PAPER_KNOWN));
    /* A migrated explicit Letter never becomes an old default again. */
    assert(!cp_config_load(root,&c) && c.printers[0].page.width==612);
    puts("PASS legacy paper: Letter migrated and persisted as automatic Italian A4; Legal retained; later explicit Letter never remigrated");
    char p[512];snprintf(p,sizeof(p),"%s/printers",root);assert(!unlink(p) && !rmdir(root));
    puts("PASS paper: persisted automatic Letter -> A4 -> Letter, margins/copies retained, explicit Letter/Legal retained");
    return 0;
}
