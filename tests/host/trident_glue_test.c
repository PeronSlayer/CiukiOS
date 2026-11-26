/* Production event mapping and allocator on the upstream register model. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <errno.h>
#include "trident_ddx_model.h"
#include "../../src/kernel/drivers/video/trident/ddx.h"
static struct chip chip;
static struct trident_arena arena;
static void *arena_alloc(void *ctx,size_t bytes)
{ (void)ctx; return trident_arena_alloc(&arena,bytes); }
static void arena_free(void *ctx,void *p,size_t bytes)
{ (void)ctx; (void)bytes; trident_arena_free(&arena,p); }
int main(void)
{
    chip_init(&chip,0x9880);
    struct xddx_services sv=chip_services(&chip);
    sv.alloc=arena_alloc; sv.free=arena_free;
    struct trident_ddx d={.services=&sv};
    struct xddx_pci pci={.vendor=0x1023,.device=0x9880,.bar0=CHIP_BAR0,.primary=true,
        .bar={CHIP_BAR0,CHIP_BAR1},.bar_bytes={chip.vram_bytes,0x20000}};
    struct fb_device f={.width=800,.height=600,.pitch=2048,.size=2048*600,.bpp=16,.present=true,
        .phys=CHIP_BAR0,.mapped=chip.vram,.red_size=5,.red_pos=11,.green_size=6,.green_pos=5,.blue_size=5};
    assert(!trident_ddx_start(&d,&pci,&f,chip.vram_bytes,true));
    assert(trident_ddx_lease_begin(&d,&pci,640,480,8,640,chip.vram_bytes,true)==-EBUSY);
    assert(trident_ddx_capabilities(&d)==3);
    struct fb_rect r={3,5,20,10};
    assert(!trident_ddx_fill(&d,&r,0x1234));
    assert(pixel_read(&chip,3,5,2048,2)==0x1234);
    assert(!trident_ddx_copy(&d,&r,10,20));
    assert(pixel_read(&chip,29,29,2048,2)==0x1234);
    r.x=-1; assert(trident_ddx_fill(&d,&r,0)==-EOPNOTSUPP);
    struct accel_cursor cursor={.foreground=0xffff,.background=0};
    cursor.mask[0]=0xffffffff; cursor.image[0]=0x80000000;
    assert(!trident_ddx_cursor_set(&d,&cursor));
    assert(!trident_ddx_cursor_move(&d,17,29));
    assert(!trident_ddx_cursor_show(&d,true));
    assert(!trident_ddx_dpms(&d,3) && (chip.gr[0x23]&3)==3);
    assert(!trident_ddx_stop(&d));
    assert(trident_ddx_quiet(&d));
    assert(!trident_ddx_lease_begin(&d,&pci,640,480,8,640,chip.vram_bytes,true));
    /* Presenter attachment must match the fullscreen owner's exact tuple. */
    assert(trident_ddx_start(&d,&pci,&f,chip.vram_bytes,true)==-EBUSY);
    struct fb_device indexed=f;
    indexed.width=640; indexed.height=480; indexed.bpp=8;
    indexed.pitch=640; indexed.size=640*480;
    assert(!trident_ddx_start(&d,&pci,&indexed,chip.vram_bytes,true));
    assert(d.lease && d.screen && trident_ddx_capabilities(&d)==1);
    assert(!trident_ddx_stop(&d));
    struct trident_info info; trident_port_info(d.port,&info);
    assert(d.lease && !d.screen && info.state==XDDX_ACTIVE);
    /* The mode provider may switch layouts while retaining its lease. */
    assert(!trident_ddx_lease_begin(&d,&pci,800,600,16,2048,chip.vram_bytes,true));
    assert(!trident_ddx_lease_end(&d));
    assert(!d.lease && trident_ddx_quiet(&d));
    assert(!trident_ddx_start(&d,&pci,&f,chip.vram_bytes,true));
    assert(!trident_ddx_stop(&d));
    trident_ddx_close(&d);
    assert(!chip.live_allocs && !chip.bad_access && !chip.bad_map);
    assert(!arena.in_use && !arena.bytes && !arena.refused && arena.backings==arena.releases);
    printf("Trident production arena: host lifecycle peak %u / %u bytes PASS\n",arena.peak,TRIDENT_ARENA_BYTES);
    void *a=trident_arena_alloc(&arena,100),*b=trident_arena_alloc(&arena,1024);
    assert(a && b && arena.in_use);
    trident_arena_free(&arena,a); trident_arena_free(&arena,b);
    assert(!arena.in_use && !arena.bytes && arena.backings==arena.releases);
    chip_free_all(&chip);
    puts("Trident kernel glue: PASS");
}
