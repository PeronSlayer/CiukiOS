/* SPDX-License-Identifier: MIT */
#include "../../../apps/files/maintenance_job.h"
#include "../../../apps/files/disk_tools.h"
#include "../../../apps/systools/systools.h"
#include "fake_vfs.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned calls[26],reports,seen_flags;
static int changed,scheduled;
static int defrag(void *ctx,int step,struct ciuki_media_defrag *r)
{
    (void)ctx; assert(r->drive==2 || r->drive==4); assert(r->generation==17);
    seen_flags=r->flags;
    if (!step) { r->finished=0; return 0; }
    calls[r->drive]++;
    if (changed) return -EAGAIN;
    r->finished=1; return r->drive==4 ? -EBUSY : 0;
}
static int scan(void *ctx,unsigned drive,uint32_t flags,struct ciuki_scandisk *r)
{
    (void)ctx; assert(flags==CIUKI_SCANDISK_FIX); calls[drive]++;
    *r=(struct ciuki_scandisk){.flags=scheduled ? CIUKI_SCANDISK_SCHEDULED : CIUKI_SCANDISK_RAN};
    return 0;
}
static void report(void *ctx,unsigned drive,int e)
{ (void)ctx; assert(drive==2 || drive==4); assert(e==0 || e==-EBUSY || e==-EAGAIN); reports++; }
static int sync_fail(void *ctx,int fd) { (void)ctx; (void)fd; return -EIO; }
int main(void)
{
    fake_image_tree();
    unsigned flags=77;
    assert(fm_defrag_settings_load(&fake_vfs,&flags)==-ENOENT && flags==77);
    fake_short_io=1;
    assert(!fm_defrag_settings_save(&fake_vfs,3));
    assert(!fm_defrag_settings_load(&fake_vfs,&flags) && flags==3);
    struct fm_vfs failed=fake_vfs; failed.sync=sync_fail;
    assert(fm_defrag_settings_save(&failed,0)==-EIO);
    assert(!fm_defrag_settings_load(&fake_vfs,&flags) && flags==3); fake_assert_clean();
    int node=fake_lookup("/system/settings/defrag.dat"); assert(node>=0);
    fake_nodes[node].data[9]^=1; flags=77;
    assert(fm_defrag_settings_load(&fake_vfs,&flags)==-EINVAL && flags==77);
    assert(!fm_defrag_settings_save(&fake_vfs,3));
    /* User A/B have distinct records; a broken record never replaces defaults. */
    assert(!setenv("USERPROFILE","/Windows/Profiles/A",1));
    assert(!fm_defrag_settings_save(&fake_vfs,0));
    assert(!setenv("USERPROFILE","/Windows/Profiles/B",1));
    assert(fm_defrag_settings_load(&fake_vfs,&flags)==-ENOENT);
    assert(!fm_defrag_settings_save(&fake_vfs,2));
    assert(!setenv("USERPROFILE","/Windows/Profiles/A",1));
    assert(!fm_defrag_settings_load(&fake_vfs,&flags) && flags==0);
    assert(!unsetenv("USERPROFILE"));
    int tool=0,drive=0;
    assert(!fm_disk_tool_parse("--disk-tool=defrag",&tool,&drive) && tool==FM_TOOL_DEFRAG && drive==-1);
    assert(!fm_disk_tool_parse("--disk-tool=backup:Z",&tool,&drive) && tool==FM_TOOL_BACKUP && drive==25);
    const char *invalid[]={"--disk-tool=", "--disk-tool=cleanup:C:", "--disk-tool=cleanup:B", "--disk-tool=defrag-foo", "--disk-tool=convert:/"};
    for (unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++) assert(fm_disk_tool_parse(invalid[i],&tool,&drive)==-EINVAL);
    uint32_t generation[26]={0}; generation[2]=generation[4]=17;
    struct fm_maintenance_host host={.defrag=defrag,.scandisk=scan,.report=report};
    assert(fm_maintenance_job(&host,&fake_vfs,FM_MAINT_DEFRAG,(1u<<2)|(1u<<4),generation,0)==-EBUSY);
    assert(calls[2]==1 && calls[4]==1 && reports==2 && seen_flags==3);
    changed=1; calls[2]=0;
    assert(fm_maintenance_job(&host,&fake_vfs,FM_MAINT_DEFRAG,1u<<2,generation,0)==-EAGAIN && calls[2]==17);
    scheduled=1;
    assert(fm_maintenance_job(&host,&fake_vfs,FM_MAINT_SCANDISK,1u<<2,generation,0)==-EAGAIN);
    scheduled=0;
    assert(!fm_maintenance_job(&host,&fake_vfs,FM_MAINT_SCANDISK,1u<<2,generation,0));
    assert(fm_maintenance_job(&host,&fake_vfs,FM_MAINT_CLEANUP,0,generation,0)==-ENODEV);
    int old=fake_file("/tmp/old.tmp",24,1),recent=fake_file("/tmp/recent.tmp",12,2);
    fake_nodes[old].meta.modified=100; fake_nodes[recent].meta.modified=8*86400;
    fake_file("/Documents/keep.txt",30,4);
    assert(!fm_maintenance_job(&host,&fake_vfs,FM_MAINT_CLEANUP,1u<<2,generation,8*86400));
    assert(fake_lookup("/tmp/old.tmp")<0 && fake_lookup("/tmp/recent.tmp")>=0 && fake_lookup("/Documents/keep.txt")>=0);
    struct st_store store; st_init(&store);
    assert(mw_apply(&store,&(struct mw_choice){.express=1},(struct st_date){2026,1,1},1)==3);
    const char *args[]={"--defrag","--scandisk","--cleanup"};
    const char *legacy[]={"/bin/defrag /all /silent","/bin/scandisk /all /autofix /silent","/bin/cleanmgr /autoclean"};
    char program[48],argument[160];
    for (unsigned i=0;i<3;i++) {
        assert(!ss_split(store.t[i].command,program,sizeof(program),argument,sizeof(argument)));
        assert(!strcmp(program,"diskmaint") && !strcmp(argument,args[i]));
        assert(!ss_split(legacy[i],program,sizeof(program),argument,sizeof(argument)));
        assert(!strcmp(program,"diskmaint") && !strcmp(argument,args[i]));
    }
    fake_assert_clean(); puts("PASS pwst: durable per-user settings, drive arguments, bounded unattended maintenance, safe Cleanup and scheduler dispatch"); fflush(stdout);
    return 0;
}
