/* Execute the physical owner's actual ring/fence/cache/watchdog paths.
 * The 2D pixel engine is separately exercised by intel_legacy_video_test.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/i810/i8103d_owner.c"
static uint32_t registers[0x80000/4];
static struct i810_engine test_engine;
static struct fb_device framebuffer;
static unsigned publications,register_writes,memory_claims,depth,steps,stop_clock,hang_ring,check_calls;
static uint64_t ticks;
static uint32_t read_reg(void *ctx,unsigned width,uint32_t reg)
{ (void)ctx; assert(width==16 || width==32); assert(reg<sizeof(registers)); return registers[reg/4]; }
static void write_reg(void *ctx,unsigned width,uint32_t reg,uint32_t value)
{
    (void)ctx; assert(width==32 && reg<sizeof(registers));
    assert((reg>=LRING && reg<=LRING+12) || reg==IRING+12 || reg==HWS_PGA || (reg>=FENCE && reg<FENCE+32));
    register_writes++;
    registers[reg/4]=value;
    if (reg==LRING && (registers[(LRING+12)/4]&1u) && !hang_ring) {
        assert(publications && registers[HWS_PGA/4]==backing+73728u); registers[(LRING+4)/4]=value;
    }
}
static uint64_t read_clock(void *ctx) { (void)ctx; steps++; if (!stop_clock) ticks+=100; return ticks; }
static void drain(void *ctx) { (void)ctx; }
uint32_t video_read(struct video_native *s,unsigned width,uint32_t reg) { return s->io.read(s->io.ctx,width,reg); }
void video_write(struct video_native *s,unsigned width,uint32_t reg,uint32_t value) { s->io.write(s->io.ctx,width,reg,value); }
int video_sync(void *ctx)
{
    struct video_native *s=ctx;
    assert(registers[IRING/4]==registers[(IRING+4)/4]); s->cpu_safe=true; return 0;
}
int video_fault(struct video_native *s,const char *why,int e)
{ (void)why; s->quarantined=true; s->ready=s->cpu_safe=false; return e; }
int video_probe_pixels(void *ctx) { assert(ctx==&test_engine.native && !borrowed); check_calls++; return 0; }
const struct fb_device *fbdev_get(void) { return &framebuffer; }
int fbdev_render3d_enter(uint32_t generation) { assert(generation==9 && !depth); depth++; return 0; }
void fbdev_render3d_leave(void) { assert(depth==1); depth--; }
bool registry_valid(int handle,gen_t generation) { (void)handle; (void)generation; return true; }
bool video_disjoint(uint32_t a,uint32_t bytes,uint32_t b,uint32_t other)
{ return (uint64_t)a+bytes<=b || (uint64_t)b+other<=a; }
void i810_dma_publish(void) { publications++; }
void render3d_device_lost(struct render3d_service *s) { s->admission=false; }
void *(kmalloc)(size_t bytes) { return malloc(bytes); }
void kfree(void *p) { free(p); }
void task_yield(void) {}
static int common_idle(struct video_native *s)
{ (void)s; return registers[PGTBL_ER/4] ? -EIO : (registers[INSTDONE/4]&0x7b)==0x7b ? 0 : -EAGAIN; }
static void setup(void)
{
    memset(registers,0,sizeof(registers)); memset(&test_engine,0,sizeof(test_engine));
    engine=&test_engine;
    framebuffer=(struct fb_device){.generation=9,.phys=0x10000000,.mapped=(void *)0x1234};
    test_engine.native=(struct video_native){.fb=framebuffer,.ready=true,.cpu_safe=true,
        .io={.read=read_reg,.write=write_reg,.now=read_clock,.drain=drain},.idle=common_idle};
    test_engine.ring=(void *)calloc(1,65536); assert(test_engine.ring);
    test_engine.ring_bytes=65536; test_engine.ring_started=true; test_engine.dma_phys=0x1800000; test_engine.aperture_bytes=64u<<20;
    test_engine.gtt_first=16000;
    device=(struct i8103d_device){.generation=9,.heap={{0x200000,0x400000},0x500000,0x1132}};
    root=0x700001; backing=0x800000;
    reservation_first=0x1ec000; reservation_bytes=device.heap.range.bytes+81920;
    registers[INSTDONE/4]=0x7b; registers[PGTBL_CTL/4]=root; registers[HWS_PGA/4]=0x12345000; registers[(IRING+12)/4]=0xf001;
    for (unsigned i=0;i<reservation_bytes/4096;i++)
        registers[(GTT+reservation_first/1024+i*4)/4]=(backing+i*4096)|1;
    aperture=calloc(1,reservation_bytes); assert(aperture);
    borrowed=false; transport_error=0; ticks=0;
    publications=register_writes=memory_claims=steps=hang_ring=check_calls=0;
}
static void dispose(void) { free((void *)aperture); aperture=0; free((void *)test_engine.ring); }
int main(void)
{
    setvbuf(stdout,0,_IONBF,0);
    static const uint32_t flush[]={0x02000001,0x03800000};
    setup(); stop_clock=1;
    struct pci_func pci={.bar={0x10000000,0x20000000}};
    assert(backing_safe(&test_engine,&pci,reservation_bytes));
    uint32_t original=backing;
    backing=framebuffer.phys+0x200000; assert(!backing_safe(&test_engine,&pci,reservation_bytes));
    backing=test_engine.dma_phys; assert(!backing_safe(&test_engine,&pci,reservation_bytes));
    backing=pci.bar[1]; assert(!backing_safe(&test_engine,&pci,reservation_bytes));
    backing=0x40000000; assert(!backing_safe(&test_engine,&pci,reservation_bytes));
    backing=original;
    assert(!enter(0,9) && !begin(0));
    assert(registers[(LRING+8)/4]==reservation_first+4096u);
    assert(!(registers[(IRING+12)/4]&1) && registers[(LRING+12)/4]==0xf001);
    assert(!fence(0,0,0x200031));
    unsigned before=register_writes;
    assert(fence(0,3,0x200031)==-EIO && register_writes==before);
    assert(fence(0,0,0x200033)==-EINVAL && register_writes==before);
    write_memory(0,device.heap.range.first,0x1234,2);
    assert(read_memory(0,device.heap.range.first,2)==0x1234);
    assert(!submit(0,flush,2) && publications==1);
    assert(!finish(0,flush,2) && !borrowed && publications==2);
    assert(registers[(IRING+12)/4]==0xf001 && registers[HWS_PGA/4]==0x12345000);
    for (unsigned i=0;i<4;i++) assert(!registers[(LRING+i*4)/4]);
    for (unsigned i=0;i<8;i++) assert(!registers[(FENCE+i*4)/4]);
    for (unsigned i=0;i<65536;i++) assert(!test_engine.ring[i]);
    assert(!check2d(0) && check_calls==1); leave(0); assert(!depth);
    before=register_writes;
    registers[(GTT+device.heap.range.first/1024)/4]^=0x1000;
    assert(enter(0,9)==-EIO && !depth && register_writes==before);
    dispose();
    for (unsigned frozen=0;frozen<2;frozen++) {
        setup(); stop_clock=frozen;
        assert(!enter(0,9) && !begin(0)); hang_ring=1;
        assert(submit(0,flush,2)==-ETIMEDOUT);
        assert(steps<5000 && finish(0,flush,2)==-EIO && borrowed);
        assert(i8103d_owner_stop(engine)==-EIO);
        assert(check2d(0)==-EIO && !check_calls);
        leave(0); dispose();
    }
    puts("i810 physical owner: exact GTT-relative LP ring, high/low exclusion, ordered cache publication, fence/register restore, alias refusal, wall/frozen watchdog, retained backing on unproved writer PASS");
    return 0;
}
