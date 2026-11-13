/* SPDX-License-Identifier: GPL-2.0-only
 * Sparse virtual disk: a valid dirty root whose read-only proof outlives
 * the former FAT-size-only startup turn cap. No large image allocation. */
#define main budget_fixture_main
#define klog budget_fixture_log
#include "test_mount_budget.c"
#undef klog
#undef main
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
struct ciuki_boot_info g_boot;
static unsigned settle_steps;
static bool bitmap_pressure;
void *__real_fs_normal_page_alloc(void);
void *__wrap_fs_normal_page_alloc(void)
{ return bitmap_pressure ? NULL : __real_fs_normal_page_alloc(); }
void klog(const char *fmt,...)
{
    char line[256]; va_list ap; va_start(ap,fmt); vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    if (strstr(line,"system volume settle")) {
        unsigned pending;
        assert(sscanf(line,"[storage] system volume settle drive=C pending=%u mode=rw steps=%u",&pending,&settle_steps)==2);
        assert(!pending);
    }
}
static int disk_read(struct blkdev *d,uint64_t lba,uint32_t n,void *out)
{
    struct media *m=d->ctx;
    if (lba>=2048) return read_blocks(&m->dev,lba-2048,n,out);
    assert(n==1); memset(out,0,512);
    if (!lba) {
        uint8_t *b=out; b[446]=0x80; b[450]=0x0c;
        fs_wr32(b+454,2048); fs_wr32(b+458,m->total); fs_wr16(b+510,0xaa55);
    }
    return 0;
}
static int disk_write(struct blkdev *d,uint64_t lba,uint32_t n,const void *buf)
{ struct media *m=d->ctx; assert(lba>=2048); return write_blocks(&m->dev,lba-2048,n,buf); }
static int disk_flush(struct blkdev *d)
{ struct media *m=d->ctx; return flush_blocks(&m->dev); }
int main(void)
{
    struct media m; init(&m,4,8); m.dirty=m.large_directory=m.orphan=true; m.directory_clusters=2048;
    struct blkdev disk=m.dev;
    disk.capacity+=2048; disk.read=disk_read; disk.write=disk_write; disk.flush=disk_flush;
    struct storage *s=storage_get(); assert(!storage_setup(s,64*1024));
    assert(!storage_add_disk(s,0,&disk));
    struct storage_volume *v=&s->volumes[2];
    assert(v->fat.mount_pending && v->fat.readonly);
    storage_scandisk_policy(s,CBI_F_SCANDISK_SKIP,false);
    assert(!storage_enable_write(s,2));
    unsigned old_bound=v->fat.fat_sectors/16u+4096u;
    bitmap_pressure=true; /* existing bounded multipass fallback, one cache workspace page */
    storage_system_volume_settle(s,v);
    bitmap_pressure=false;
    assert(!v->fat.mount_pending && !v->fat.readonly && v->fat.dirty_preserved);
    assert(settle_steps>old_bound && !v->fat.dirty_recovered && !v->fat.repaired_lost);
    storage_destroy(s); assert(!fs_host_memory_live());
    printf("PASS system-volume settle: %u bounded steps exceed former cap %u, dirty C: is writable before services\n",settle_steps,old_bound);
    return 0;
}
