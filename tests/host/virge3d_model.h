/* Independent host S3d register decoder, no scalar/encoder implementation calls.
 * Models the restricted documented scanline path, not silicon qualification.
 * GPL-2.0-only */
#ifndef CIUKI_VIRGE3D_MODEL_H
#define CIUKI_VIRGE3D_MODEL_H
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "../../src/kernel/drivers/video/s3virge/virge3d.h"
struct virge_model {
    uint8_t ram[0x400000];
    uint32_t reg[0x10000/4];
    uint32_t first,end,reads,writes,memory_writes,draws,fragments,quarantines;
    unsigned fifo_after;
    /* fx-trust-hw: red levels added to fragments of draws after bias_after (numeric only). */
    unsigned color_bias, bias_after;
    bool fifo_stuck,dead,clock_stuck,busy,damage,restore_fault,locked,drop;
    uint64_t clock;
};
static uint32_t vm_u32(const struct virge_model *m,unsigned at,unsigned bytes)
{
    assert(at>=m->first && at+bytes<=m->end);
    uint32_t v=0; memcpy(&v,m->ram+at,bytes); return v;
}
static bool vm_compare(unsigned src,unsigned dst,unsigned f)
{
    switch(f) {
    case 0:return false; case 1:return src>dst; case 2:return src==dst;
    case 3:return src>=dst; case 4:return src<dst; case 5:return src!=dst;
    case 6:return src<=dst; default:return true;
    }
}
static void vm_triangle(struct virge_model *m)
{
    if (m->drop) { m->draws++; return; } /* fx-3dquar: consumes, draws nothing */
#define VR(reg_) m->reg[(reg_)/4]
    uint32_t cmd=VR(0xb500);
    if (((cmd>>27)&15)==15) return;
    assert((cmd&0x80000000) && ((cmd>>2)&7)==2 && !(cmd&1));
    assert((VR(0xb57c)&0x80000000) && !(VR(0xb57c)&0x7ff));
    unsigned count=(VR(0xb57c)>>16)&0x7ff,start_y=VR(0xb578)&0x7ff;
    int64_t major=(int32_t)VR(0xb574),minor=(int32_t)VR(0xb56c);
    unsigned color_base=VR(0xb4d8)&0x3ffff8,z_base=VR(0xb4d4)&0x3ffff8;
    unsigned stride=(VR(0xb4e4)>>16)&0xff8,zstride=VR(0xb4e8)&0xff8;
    assert(count && start_y+1>=count);
    for (unsigned line=0;line<count;line++) {
        unsigned y=start_y-line;
        int first=(int)((major+1048575)/1048576),end=(int)((minor+1048575)/1048576);
        for (int x=first;x<end;x++) {
            if (x<(int)((VR(0xb4dc)>>16)&2047) || x>(int)(VR(0xb4dc)&2047) ||
                y<((VR(0xb4e0)>>16)&2047) || y>(VR(0xb4e0)&2047)) continue;
            unsigned z=VR(0xb55c)>>15;
            if (((cmd>>24)&3)!=3 && !vm_compare(z,vm_u32(m,z_base+y*zstride+(unsigned)x*2,2),(cmd>>20)&7)) continue;
            unsigned pixel[4];
            for (unsigned channel=0;channel<4;channel++) {
                unsigned offset=(channel==0 || channel==1) ? 0 : 4,shift=(channel&1)*16;
                int64_t value=(int16_t)(VR(0xb54c+offset)>>shift);
                value+=(int64_t)(int16_t)(VR(0xb544+offset)>>shift)*line;
                value+=(int64_t)(int16_t)(VR(0xb53c+offset)>>shift)*((int64_t)x*1048576-major)/1048576;
                int c=(int)((value+64)/128);
                pixel[channel]=c<0 ? 0 : c>255 ? 255 : (unsigned)c;
            }
            unsigned op=(cmd>>27)&15;
            if (op==2) {
                assert(((cmd>>12)&7)==4 && !(cmd&0xe0));
                unsigned tx=VR(0xb538)>>19,ty=VR(0xb534)>>19;
                unsigned tex=vm_u32(m,(VR(0xb4ec)&0x3ffff8)+ty*(VR(0xb4e4)&0xff8)+tx*4,4);
                for (unsigned c=0;c<4;c++) pixel[c]=(tex>>(c*8))&255;
            } else assert(op==0);
            unsigned at=color_base+y*stride+(unsigned)x*3;
            uint32_t dst=vm_u32(m,at,3),out=0;
            for (unsigned c=0;c<3;c++) {
                unsigned v=pixel[c];
                if (((cmd>>18)&3)==3) v=(v*pixel[3]+((dst>>(c*8))&255)*(255-pixel[3])+127)/255;
                out|=v<<(c*8);
            }
            if (m->color_bias && m->draws>=m->bias_after) {
                unsigned red=out>>16&255; red=red>=128 ? red-m->color_bias : red+m->color_bias;
                out=(out&~0xff0000u)|(red<<16);
            }
            assert(at>=m->first && at+3<=m->end); memcpy(m->ram+at,&out,3);
            if (cmd&(1u<<23)) { unsigned at_z=z_base+y*zstride+(unsigned)x*2;
                assert(at_z>=m->first && at_z+2<=m->end); memcpy(m->ram+at_z,&z,2); }
            m->fragments++;
        }
        major+=(int32_t)VR(0xb570); minor+=(int32_t)VR(0xb568);
    }
    m->draws++;
    if (m->damage) m->ram[color_base-1]^=1;
#undef VR
}
static uint32_t vm_read(void *ctx,uint32_t reg)
{
    struct virge_model *m=ctx; m->reads++;
    if (m->dead) return UINT32_MAX;
    if (reg==0x8504) {
        if (m->fifo_stuck || (m->fifo_after && m->writes>=m->fifo_after)) return 0;
        return m->busy && m->draws ? 0x1000 : 0x3000;
    }
    assert(reg<0x10000 && !(reg&3));
    if (m->restore_fault && m->draws && reg==0xb574 && m->writes>42) return 0xabcdef;
    return m->reg[reg/4];
}
static void vm_write(void *ctx,uint32_t reg,uint32_t value)
{
    struct virge_model *m=ctx; assert(m->locked);
    assert(reg==0xb500 || (reg>=0xb4d4 && reg<=0xb4ec && !(reg&3)) ||
           (reg>=0xb504 && reg<=0xb57c && !(reg&3)));
    /* Separate mask table from the manual: undefined reserved read bits
     * remain visible and must never be echoed as one on a write. */
    uint32_t mask=UINT32_MAX;
    switch (reg) {
    case 0xb4d4: case 0xb4d8: case 0xb4ec: mask=0x3ffff8;break;
    case 0xb4dc: case 0xb4e0: mask=0x7ff07ff;break;
    case 0xb4e4:mask=0xff80ff8;break;
    case 0xb4e8:mask=0xff8;break;
    case 0xb504:case 0xb508:mask=0xfffff;break;
    case 0xb514:case 0xb530:case 0xb534:case 0xb538:case 0xb55c:
    case 0xb564:case 0xb56c:case 0xb574:mask=0x7fffffff;break;
    case 0xb54c:case 0xb550:mask=0x7fff7fff;break;
    case 0xb578:mask=0x7ff;break;
    case 0xb57c:mask=0x87ff07ff;break;
    }
    assert(!(value&~mask));
    m->reg[reg/4]=(m->reg[reg/4]&~mask)|value; m->writes++;
    if (reg==0xb500 && !(value&1)) vm_triangle(m);
    if (reg==0xb57c && (m->reg[0xb500/4]&1) && ((m->reg[0xb500/4]>>27)&15)!=15) assert(0);
}
static int vm_read_memory(void *ctx,uint32_t offset,void *data,uint32_t bytes)
{
    struct virge_model *m=ctx;
    assert(m->locked && offset>=m->first && (uint64_t)offset+bytes<=m->end);
    memcpy(data,m->ram+offset,bytes); return 0;
}
static int vm_write_memory(void *ctx,uint32_t offset,const void *data,uint32_t bytes)
{
    struct virge_model *m=ctx;
    assert(m->locked && offset>=m->first && (uint64_t)offset+bytes<=m->end);
    memcpy(m->ram+offset,data,bytes); m->memory_writes++; return 0;
}
static uint64_t vm_now(void *ctx)
{ struct virge_model *m=ctx; if (!m->clock_stuck) m->clock++; return m->clock; }
static int vm_enter(void *ctx)
{ struct virge_model *m=ctx; assert(!m->locked); m->locked=true; return 0; }
static void vm_leave(void *ctx)
{ struct virge_model *m=ctx; assert(m->locked); m->locked=false; }
static void vm_quarantine(void *ctx) { ((struct virge_model *)ctx)->quarantines++; }
static void vm_init(struct virge_model *m,struct virge3d_device *d)
{
    memset(m,0,sizeof(*m)); m->first=0x100000; m->end=0x400000;
    memset(m->ram,0x59,sizeof(m->ram)); m->reg[0xb500/4]=0xf8000000;
    *d=(struct virge3d_device){.device=0x5631,.generation=42,.heap={m->first,m->end-m->first},
        .mode_width=64,.mode_height=64,
        .io={m,vm_read,vm_write,vm_read_memory,vm_write_memory,vm_now,vm_enter,vm_leave,vm_quarantine}};
}
#endif
