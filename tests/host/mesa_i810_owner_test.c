/* SPDX-License-Identifier: MIT
 * Actual BIOS owner ring and copied transfer paths. The frozen fixture
 * supplies MMIO, never a second owner or a rendering implementation. */
#define main frozen_owner_main
#include "mesa_i810_owner_fixture.inc"
#undef main
static unsigned faults;
void kpreempt_point(void) { assert(!depth); }
void i8103d_fault(struct i8103d_device *d,bool charge) { (void)charge;d->lost=true;faults++; }
static void prepare_mesa(void) {
    setup();stop_clock=1;device.qualified=true;device.width=640;device.height=480;
    framebuffer.width=640;framebuffer.height=480;framebuffer.pitch=1280;framebuffer.size=640*480*4;
    framebuffer.bpp=16;framebuffer.red_size=5;framebuffer.red_pos=11;framebuffer.green_size=6;framebuffer.green_pos=5;framebuffer.blue_size=5;
    framebuffer.mapped=calloc(1,framebuffer.size);assert(framebuffer.mapped);test_engine.native.fb=framebuffer;
}
static void finish_mesa(void) {free(framebuffer.mapped);dispose();}
int main(void) {
    setbuf(stdout,NULL);prepare_mesa();
    struct i810_mesa_config c={.chipset=0x1132,.width=640,.height=480,.heap_first=device.heap.range.first,.heap_bytes=device.heap.range.bytes};
    assert(!i810_mesa_plan(&c));
    assert(!i8103d_mesa_initialize(&device,&c) && !borrowed && !depth && !faults);
    assert(registers[(IRING+12)/4]==0xf001 && registers[HWS_PGA/4]==0x12345000);
    uint16_t pixels[32],copy[32];for(unsigned i=0;i<32;i++)pixels[i]=i?0x1234:0xabcd;
    assert(!i8103d_mesa_transfer(&device,&c,CIUKI_DRM_FRONT,0,pixels,sizeof(pixels),true));
    assert(!i8103d_mesa_transfer(&device,&c,CIUKI_DRM_FRONT,0,copy,sizeof(copy),false) && !memcmp(copy,pixels,sizeof(copy)));
    unsigned before=register_writes;
    assert(i8103d_mesa_transfer(&device,&c,CIUKI_DRM_TEXTURE,c.texture_bytes-2,pixels,4,true)==-EINVAL);
    assert(i8103d_mesa_transfer(&device,&c,CIUKI_DRM_FRONT,1,pixels,2,true)==-EINVAL && register_writes==before);
    assert(!i8103d_mesa_present(&device,&c,&framebuffer) && !borrowed && !depth);
    const uint32_t *ring=(const void *)(aperture+4096);
    assert(ring[0]==0x50c00004u && ring[3]==0 && ring[5]==c.front);
    assert(!i8103d_mesa_present_plane(&device,&c,&framebuffer,CIUKI_DRM_BACK));
    assert(ring[0]==0x50c00004u && ring[3]==0 && ring[5]==c.back);
    assert(!i8103d_mesa_present_plane(&device,&c,&framebuffer,CIUKI_DRM_FRONT));
    assert(ring[0]==0x50c00004u && ring[3]==0 && ring[5]==c.front);
    framebuffer.bpp=32;framebuffer.pitch=640*4;framebuffer.red_size=framebuffer.green_size=framebuffer.blue_size=8;
    framebuffer.red_pos=16;framebuffer.green_pos=8;test_engine.native.fb=framebuffer;
    assert(i8103d_mesa_present_plane(&device,&c,&framebuffer,CIUKI_DRM_BACK)==-EOPNOTSUPP);
    assert(!i8103d_mesa_present(&device,&c,&framebuffer));
    assert(*(uint32_t *)framebuffer.mapped==i8103d_expand565(0xabcd));
    *(uint32_t *)(aperture+c.back-4096-reservation_first)=0;
    assert(i8103d_mesa_guards(&device,&c,false)==-EIO && device.guard_overrun && faults==1 && !depth);
    finish_mesa();
    prepare_mesa();hang_ring=1;
    static const uint32_t words[]={0x02000001,0};
    assert(i8103d_mesa_submit(&device,words,2)==-EIO && borrowed && device.dirty && !depth);
    assert(i8103d_owner_stop(engine)==-EIO);
    finish_mesa();
    puts("Actual owner: private heap fill, canonical baseline, RGB565 GPU present, 32-bit conversion, bounded transfer, guard failure and hung-ring retention PASS");
}
