/* Compile the production UniChrome display adapter whole (fx-chromefin part
 * 14, review r6 finding 1): its resident heap, resident_release, stop_adapter
 * with release_resources, native_io and module exit run unchanged. Only the
 * activation seam below is exported (the recipe localizes every other
 * global). SPDX-License-Identifier: GPL-2.0-only */
#define UC_HOST_TEST
#include <stdio.h>
#include <stdlib.h>
#include "src/kernel/drivers/video/unichrome/driver.c"
#include "openchrome_recovery.h"
/* Each end-to-end case is a new boot of the adapter: the same-boot
 * quarantine and block of the previous case are not carried. The boot
 * attempt marker is persisted (marker_io is FAT I/O in the worker hooks,
 * not a stage of the stop chain). Eligibility and owner_of select
 * functions[3] (display_driver_select); uma_size decodes only 16-64 MiB
 * (Linux via-core.c), so the 8 MiB VRAM model passes its size here. */
struct uc_engine *chrome_driver_activate(const struct fb_device *fb,const struct pci_func *p,uint32_t vram)
{
    engine=(struct uc_engine){0};
    blocked=marker_retained=false;marker_persisted=true;decision="pending";
    return activate(fb,p,vram)==&engine.ops ? &engine : NULL;
}
struct uc_engine *chrome_driver_engine(void) { return &engine; }
/* The production UNICHROM.CKM exit: resident heap, register window, the 3D
 * owner's window, the DDX module windows. */
void chrome_driver_exit(void) { unichrome_module_exit(); }
bool chrome_driver_resident_live(void) { return resident.initialized && resident.claim>=0; }
/* Kernel services that this composition does not reach: activation enters
 * after eligibility (display core selection) and the boot attempt marker
 * (FAT I/O), and no WC alias is proved. Each one fails the run if reached. */
static _Noreturn void unreached(const char *what)
{ fprintf(stderr,"openchrome recovery driver: unreached %s\n",what);abort(); }
volatile uint64_t g_ticks;
bool display_accel_disabled(const char **reason) { (void)reason;unreached(__func__); }
const struct display_driver *display_driver_select(const struct fb_device *fb,const struct display_driver *const *table,
                                                   unsigned count,const struct pci_func **out)
{ (void)fb;(void)table;(void)count;(void)out;unreached(__func__); }
/* The display layer's record and desktop_presented hooks (which schedule
 * the background 3D qualification) are never called here. */
void uc3d_boot_diagnostic(struct uc_engine *e,const struct fb_device *fb,struct vfs *vfs,uint32_t measured)
{ (void)e;(void)fb;(void)vfs;(void)measured;unreached(__func__); }
void uc3d_desktop_presented(uint32_t generation) { (void)generation;unreached(__func__); }
int vfs_table_init(struct vfs *v,struct vfs_table *t,unsigned drive) { (void)v;(void)t;(void)drive;unreached(__func__); }
void vfs_table_destroy(struct vfs_table *t) { (void)t;unreached(__func__); }
int vfs_stat(struct vfs_table *t,const char *path,struct fat_entry *e) { (void)t;(void)path;(void)e;unreached(__func__); }
int vfs_open(struct vfs_table *t,const char *path,unsigned flags,enum vfs_share share,uint8_t attr)
{ (void)t;(void)path;(void)flags;(void)share;(void)attr;unreached(__func__); }
int vfs_truncate(struct vfs_table *t,int fd,uint64_t size) { (void)t;(void)fd;(void)size;unreached(__func__); }
int vfs_write(struct vfs_table *t,int fd,const void *p,size_t n,size_t *done)
{ (void)t;(void)fd;(void)p;(void)n;(void)done;unreached(__func__); }
int vfs_commit(struct vfs_table *t,int fd) { (void)t;(void)fd;unreached(__func__); }
int vfs_close(struct vfs_table *t,int fd) { (void)t;(void)fd;unreached(__func__); }
/* resident_cpu's write-combined alias: no cache-alias proof on the model,
 * so offscreen_cpu publishes no CPU pointer (resident_heap.h). */
bool vmm_cache_alias_ok(uint32_t physical,uint32_t bytes,uint32_t flags) { (void)physical;(void)bytes;(void)flags;return false; }
void *vmm_alias_write_combined(void *w,uint32_t capacity,uint32_t phys,uint32_t bytes)
{ (void)w;(void)capacity;(void)phys;(void)bytes;unreached(__func__); }
/* The device model has no write-combining buffer to drain. */
void framebuffer_write_drain(void) {}
