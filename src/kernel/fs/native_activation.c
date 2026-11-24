/* Layout selection of the system volume at boot (docs/validation/fx-layout.md
 * R3-4): the builder's sealed baseline marker selects layout 1.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include "native_namespace.h"
#include "native_executor.h"
#include "vfs.h"
#include "vfs_table_pages.h" /* fx-bootmap: tables outside the boot map */
#pragma weak nl_exec_admission /* harnesses without the migration executor */
#ifdef FS_HOST
#include <stdio.h>
#define layout_log(...) do { printf(__VA_ARGS__); putchar('\n'); } while (0)
#else
#include <ciuki/kernel.h>
#include <ciuki/storage.h>
#define layout_log(...) klog(__VA_ARGS__)
#endif

static struct nl_namespace boot_views;

static int present(struct vfs_table *t,unsigned drive,const char *path,bool directory)
{
    char full[80]; struct fat_entry e;
    full[0]=(char)('A'+drive); full[1]=':'; memcpy(full+2,path,strlen(path)+1);
    int r=vfs_stat(t,full,&e);
    if(r) return r;
    return ((e.attr&FAT_ATTR_DIR)!=0)==directory ? 0 : -FS_EUCLEAN;
}
static int load(struct vfs_table *t,unsigned drive,struct nl_namespace *n)
{
    char full[80]; full[0]=(char)('A'+drive); full[1]=':'; memcpy(full+2,NL_NS_MARKER,sizeof(NL_NS_MARKER));
    int fd=vfs_open(t,full,VFS_READ,VFS_DENY_WRITE,0); if(fd<0) return fd;
    struct nl_marker *m=fs_alloc(sizeof(*m)); char *chunk=fs_alloc(512);
    int e=m && chunk ? 0 : -FS_ENOMEM;
    if(!e) nl_marker_begin(m,n);
    while(!e) {
        size_t done=0; e=vfs_read(t,fd,chunk,512,&done);
        if(e || !done) break;
        e=nl_marker_feed(m,n,chunk,done);
    }
    if(!e) e=nl_marker_end(m,n);
    if(m) fs_free(m);
    if(chunk) fs_free(chunk);
    vfs_close(t,fd); return e;
}
int native_layout_probe(struct vfs *v,unsigned drive)
{
    if(!v || drive>=26) return -FS_EINVAL;
    if(native_layout_views(v,drive)) return 1;
    /* Too large for the kernel heap: a NORMAL page run per probe (fx-bootmap). */
    struct vfs_table *t;
    int e=vfs_table_open(v,&t,drive); if(e) return e;
    int marker=present(t,drive,NL_NS_MARKER,false);
    /* An unreadable anchor is retried once; a volume whose layout cannot be
     * read is not served as layout 0 (the legacy policy on a native tree
     * would leave every profile unmanaged). */
    if(marker && marker!=-FS_ENOENT && marker!=-FS_ENOTDIR) marker=present(t,drive,NL_NS_MARKER,false);
    /* NLAY is the move journal only: with it, the executor's selector says
     * which layout is complete (fx-layout lead decision 2026-11-15). A
     * journal the executor did not admit withholds the volume. */
    int journal=present(t,drive,NL_EXEC_JOURNAL,true); unsigned selected=0;
    if(journal==-FS_ENOENT || journal==-FS_ENOTDIR) journal=1;
    else if(!journal) journal=nl_exec_admission ? nl_exec_admission(v,drive,&selected) : -FS_EUCLEAN;
    else if(journal>0) journal=-FS_EUCLEAN;
    if((marker==-FS_ENOENT || marker==-FS_ENOTDIR) && (journal==1 || (!journal && !selected))) { vfs_table_close(&t); return 0; } /* layout 0 */
    e=marker ? marker==-FS_ENOENT || marker==-FS_ENOTDIR ? -FS_EUCLEAN : marker : journal<0 ? journal : !journal && selected!=1 ? -FS_EUCLEAN : 0;
    /* A marker on anything but a complete native tree selects nothing. */
    if(!e) e=present(t,drive,"/CiukiOS/System",true);
    if(!e) e=present(t,drive,"/CiukiOS/Users",true);
    if(!e) e=present(t,drive,"/CiukiOS/Shared",true);
    if(!e) { int legacy=present(t,drive,"/Windows",true); e=legacy==-FS_ENOENT ? 0 : -FS_EUCLEAN; }
    if(!e) {
        nl_namespace_free(&boot_views); nl_namespace_init(&boot_views,1);
        e=nl_namespace_defaults(&boot_views);
        if(!e) e=load(t,drive,&boot_views);
    }
    vfs_table_close(&t);
    if(!e) nl_namespace_seal(&boot_views); /* fx-deskspin: listings compare stored parent mappings */
    if(!e) e=native_layout_bind(v,drive,&boot_views);
    if(e) {
        nl_namespace_free(&boot_views);
        /* Fail closed: legacy policy on a native tree would leave profiles
         * unmanaged. The existing recovery gate refuses every access. */
        vfs_lock(v,0);
        if(v->volumes[drive]) { v->volumes[drive]->layout_recovery=true; v->lookup_epoch++; }
        vfs_unlock(v);
        layout_log("[layout] system volume %c: native marker refused error=%d; volume withheld",'A'+drive,e);
        return e;
    }
    layout_log("[layout] system volume %c: layout=1 generation=1 views=%u (%s)",'A'+drive,boot_views.count,journal==1 ? "baseline marker" : "migrated, journal kept");
    return 1;
}
void native_layout_release(struct vfs *v)
{
    if(!native_layout_active() || native_layout_views(v,2)==&boot_views) { native_layout_unbind(v); nl_namespace_free(&boot_views); }
}
#ifndef FS_HOST
void native_layout_boot(void)
{
    struct storage *s=storage_get();
    if(!s || !s->ready || !s->vfs.volumes[2]) return;
    if(!native_layout_probe(&s->vfs,2)) klog("[layout] system volume C: layout=0");
}
#endif
