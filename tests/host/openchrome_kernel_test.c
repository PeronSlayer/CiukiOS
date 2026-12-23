/* Real kernel resource adapter + actual complete DDX. The underlying device
 * model is shared with the source-boundary fixture. SPDX-License-Identifier: MIT */
#define main source_boundary_main
#include "openchrome_port_test.c"
#undef main
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include "../../src/kernel/drivers/video/unichrome/ddx.h"
#include "../../src/kernel/drivers/video/unichrome/regs.h"
#include "../../src/kernel/drivers/video/resident_heap.h"
/* The register file when a recovery result is logged (held_text_enter: after
 * the refused EnterVT programmed the mode, before the unwind). */
static uint8_t logged_seq[256],logged_crtc[256];
static unsigned recovery_records;
/* fx-chromerec Part 11 (review r8 finding 4): refused legacy releases of a
 * failed away teardown, logged only when the result changes. */
static unsigned teardown_release_records;
void klog(const char *format,...)
{
    if (strstr(format,"teardown_legacy_release error=")) teardown_release_records++;
    if (strstr(format,"recovery=")) {
        memcpy(logged_seq,seq,sizeof(seq));memcpy(logged_crtc,crtc,sizeof(crtc));recovery_records++;
        va_list ap;va_start(ap,format);vfprintf(stderr,format,ap);va_end(ap);fputc('\n',stderr);
    }
}
static bool recovery_skip_copy;

static unsigned page_calls,page_fail_at,page_nodes;
static size_t page_live_bytes,page_run_limit;
union chrome_page_header { size_t bytes; uint8_t alignment[32]; };
void *chrome_kpages_alloc(size_t bytes)
{
    if (++page_calls==page_fail_at || (page_run_limit && bytes>page_run_limit)) return NULL;
    union chrome_page_header *p=calloc(1,sizeof(*p)+bytes);
    if (!p) return NULL;
    p->bytes=bytes;page_nodes++;page_live_bytes+=bytes;return p+1;
}
void chrome_kpages_free(void *ptr,size_t bytes)
{
    if (!ptr) return;
    union chrome_page_header *p=(union chrome_page_header *)ptr-1;
    assert(page_nodes && p->bytes==bytes && page_live_bytes>=bytes);
    page_nodes--;page_live_bytes-=bytes;free(p);
}

struct ciuki_boot_info g_boot;
#ifdef CHROME_DOS_BROKER
#include "openchrome_dos_broker.h"
#define claims (chrome_bios_registry_entries())
#define claim_count (chrome_bios_registry_count())
static unsigned claim_calls,fail_claim;
#else
static struct resource claims[64];
static char claim_names[64][64]; /* registry_claim owns its bounded name */
static unsigned claim_count,claim_epoch=100,claim_calls,fail_claim;
#endif
static uint8_t *pixels;
static unsigned reserved_windows,live_aliases;
static unsigned map_calls,fail_mapping;
static bool stale,busy;
static bool resident_retrace;
static unsigned retrace_reads;
static unsigned resident_return_refusals;
static int refuse_resident_return(void *ctx)
{
    assert(ctx);
    resident_return_refusals++;
    return -EBUSY;
}
#ifdef CHROME_DRI_KERNEL
static bool refuse_bo_release,xvmc_compose_busy;
static bool xvmc_storage_model;
static uint32_t xvmc_mpeg_status,xvmc_hqv_status;
static unsigned xvmc_mpeg_reads,xvmc_hqv_reads;
static uint64_t xvmc_hqv_address;
static bool xvmc_read_fault;
#endif
static struct pci_func functions[]={
    {.vendor=0x1106,.device=0x3188,.class_code=6},
    {.fn=3,.vendor=0x1106,.device=0x3205,.class_code=6},
    {.dev=1,.vendor=0x1106,.device=0xb188,.class_code=6,.subclass=4},
    {.bus=1,.vendor=0x1106,.device=0x3108,.class_code=3,.command=3,
        .bar={0xe0000000,0xd0000000}}
};
unsigned pci_count(void){return ARRAY_SIZE(functions);}
const struct pci_func *pci_get(unsigned i){return i<pci_count()?&functions[i]:NULL;}
uint32_t pci_bar_bytes(const struct pci_func *p,unsigned bar)
{ return p==&functions[3]?(bar==0?8u*1024*1024:bar==1?4u*1024*1024:0):0; }
uint32_t uc_test_cfg(const struct pci_func *p,unsigned offset)
{ uint32_t v=0;assert(!pci_read(NULL,p->bus,p->dev,p->fn,offset,&v));return v; }
#ifdef CHROME_DOS_BROKER
/* fx-chromerec Part 10 (review r7 finding 1): the DOS session's CPU span
 * claim is refused once (session_storage_park: the park stays partial). */
static bool dos_session_claim_refusal;
#endif
int registry_claim(enum res_type type,uint32_t first,uint32_t end,const char *name,bool share)
{
    if(++claim_calls==fail_claim)return -ENOMEM;
#ifdef CHROME_DOS_BROKER
    if (dos_session_claim_refusal && !strcmp(name,"unichrome-dos-session")) { dos_session_claim_refusal=false;return -EBUSY; }
    return chrome_bios_registry_claim(type,first,end,name,share);
#else
    assert(first<end);
    for(unsigned i=0;i<claim_count;i++)if(claims[i].state!=RS_RELEASED &&
        claims[i].type==type && first<claims[i].end && claims[i].start<end)return -EBUSY;
    unsigned n=0;while(n<claim_count && claims[n].state!=RS_RELEASED)n++;
    assert(n<ARRAY_SIZE(claims));if(n==claim_count)claim_count++;
    assert(strlen(name)<sizeof(claim_names[n]));
    memmove(claim_names[n],name,strlen(name)+1);
    claims[n]=(struct resource){.type=type,.start=first,.end=end,.owner=claim_names[n],
        .shareable=share,.generation=++claim_epoch,.state=RS_CLAIMED};return n;
#endif
}
const struct resource *registry_get(unsigned i){return i<claim_count?&claims[i]:NULL;}
void registry_inventory(struct registry_inventory_copy *out)
{
    *out=(struct registry_inventory_copy){0};
    out->truncated=claim_count>ARRAY_SIZE(out->resources);
    out->resource_count=out->truncated?ARRAY_SIZE(out->resources):claim_count;
    memcpy(out->resources,claims,out->resource_count*sizeof(out->resources[0]));
}
bool registry_valid(int h,gen_t g)
#ifdef CHROME_DOS_BROKER
{ return chrome_bios_registry_valid(h,g); }
int registry_activate(int h,gen_t g) { return chrome_bios_registry_activate(h,g); }
static bool session_release_refusal;
/* fx-chromerec Part 9 (review r6 finding 5): the owner's A0000h-BFFFFh
 * window lease cannot be released while this is set (its ports can). */
static bool window_release_refusal;
static unsigned window_release_refusals;
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{
    if (session_release_refusal && claims[h].owner && !strcmp(claims[h].owner,"unichrome-ddx")) {
        session_release_refusal=false;return -EBUSY;
    }
    if (window_release_refusal && claims[h].owner && !strcmp(claims[h].owner,"unichrome-ddx") &&
        claims[h].type==RES_MMIO && claims[h].start==0xa0000) {
        window_release_refusals++;return -EBUSY;
    }
    return chrome_bios_registry_quiesce(h,g,proof);
}
int registry_release(int h,gen_t g) { return chrome_bios_registry_release(h,g); }
int registry_quarantine(int h,gen_t g) { return chrome_bios_registry_quarantine(h,g); }
#else
{ return h>=0 && (unsigned)h<claim_count && claims[h].generation==g && claims[h].state==RS_ACTIVE; }
int registry_activate(int h,gen_t g)
{ assert(claims[h].generation==g && claims[h].state==RS_CLAIMED);claims[h].state=RS_ACTIVE;return 0; }
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{
#ifdef CHROME_DRI_KERNEL
    if(refuse_bo_release && claims[h].owner && !strcmp(claims[h].owner,"unichrome-ddx-bo"))return -EBUSY;
#endif
    if(!registry_valid(h,g) || !proof(h,g))return -EIO;claims[h].state=RS_QUIESCING;return 0;
}
int registry_release(int h,gen_t g)
{ assert(claims[h].generation==g && (claims[h].state==RS_QUIESCING || claims[h].state==RS_CLAIMED));claims[h].state=RS_RELEASED;return 0; }
int registry_quarantine(int h,gen_t g)
{ assert(claims[h].generation==g);claims[h].state=RS_QUARANTINED;return 0; }
#endif
void *vmm_reserve_mmio(uint32_t n){reserved_windows++;return malloc(n);}
void vmm_release_mmio(void *p,uint32_t n){(void)n;assert(reserved_windows);reserved_windows--;free(p);}
void *vmm_replace_mmio(void *p,uint32_t capacity,uint32_t at,uint32_t n)
{
    (void)at;assert(p && n<=capacity);if(++map_calls==fail_mapping)return NULL;live_aliases++;
#ifdef CHROME_REAL_PLATFORM
    /* fx-chromefin part 14: unichrome/driver.c maps its register BAR; the
     * window is the device model's register file (UC_HOST_TEST native_io
     * and ddx.c physical access already reach the same model). */
    if(at==0xd0000000u && n==UC_MMIO_BYTES)return (void *)registers;
#endif
    return p;
}
void *vmm_replace_framebuffer(void *p,uint32_t capacity,uint32_t at,uint32_t n)
{ assert(p && capacity>=n && at==0xe0000000 && n==8u*1024*1024);if(++map_calls==fail_mapping)return NULL;live_aliases++;return pixels; }
void vmm_revoke_mmio(void *p,uint32_t n){(void)p;(void)n;assert(live_aliases);live_aliases--;}
uint8_t uc_test_port_in(uint16_t p)
{
    if(resident_retrace && (p==0x3da || p==0x3ba))return (++retrace_reads&1)?0:8;
    return port_in(NULL,p);
}
void uc_test_port_out(uint16_t p,uint8_t v){port_out(NULL,p,v);}
int uc_test_physical_read(uint64_t a,unsigned w,uint32_t *v){
#ifdef CHROME_DRI_KERNEL
    if(xvmc_compose_busy && a==0xd0000298 && w==32){*v=0x80000000u;return 0;}
    if(xvmc_storage_model && w==32) {
        if(a==0xd0000c54) {
            xvmc_mpeg_reads++;
            if(xvmc_read_fault)return -EIO;
            *v=xvmc_mpeg_status;return 0;
        }
        if(a==0xd00003d0 || a==0xd00013d0) {
            xvmc_hqv_reads++;xvmc_hqv_address=a;*v=xvmc_hqv_status;return 0;
        }
    }
#endif
    return physical_read(NULL,a,w,v);
}
int uc_test_physical_write(uint64_t a,unsigned w,uint32_t v)
{
    int error=physical_write(NULL,a,w,v);
    if(!error && !recovery_skip_copy && a==0xd0000000 && w==32 && (v&0xff000001u)==0xcc000001u) {
        /* Literal H2 register grammar, independent of the DDX's macros. */
        unsigned cpp=(registers[1]&0x300)==0x300?4:2;
        unsigned sp=(registers[0x38/4]&0x7fff)*8,dp=((registers[0x38/4]>>16)&0x7fff)*8;
        unsigned sx=registers[0x08/4]&0xffff,sy=registers[0x08/4]>>16;
        unsigned dx=registers[0x0c/4]&0xffff,dy=registers[0x0c/4]>>16;
        unsigned width=(registers[0x10/4]&0xffff)+1,height=(registers[0x10/4]>>16)+1;
        int step_x=v&0x8000?-1:1,step_y=v&0x4000?-1:1;
        for(unsigned y=0;y<height;y++)for(unsigned x=0;x<width;x++) {
            uint32_t src=(registers[0x30/4]<<3)+(sy+y*step_y)*sp+(sx+x*step_x)*cpp;
            uint32_t dst=(registers[0x34/4]<<3)+(dy+y*step_y)*dp+(dx+x*step_x)*cpp;
            assert(src+cpp<=8u*1024*1024 && dst+cpp<=8u*1024*1024);
            memmove(pixels+dst,pixels+src,cpp);
        }
    }
    return error;
}
int udelay(uint32_t us){clock_us+=us;return 0;}
void kpreempt_point(void){}
static uint32_t io_read(void *ctx,unsigned r)
{ (void)ctx;uint32_t v;assert(!physical_read(NULL,0xd0000000+r,32,&v));return r==UC_STATUS && busy?0:v; }
static void io_write(void *ctx,unsigned r,uint32_t v)
{ (void)ctx;assert(!physical_write(NULL,0xd0000000+r,32,v)); }
static uint8_t indexed(void *ctx,bool sr,uint8_t i){(void)ctx;return sr?seq[i]:crtc[i];}
/* fx-chromerec Part 7 (review r4 finding 2): the order of CRTC writes. */
static uint8_t crtc_order[32];
static unsigned crtc_writes;
static void indexed_write(void *ctx,bool sr,uint8_t i,uint8_t v)
{
    (void)ctx;
    if(sr)seq[i]=v;
    else { crtc[i]=v; if(crtc_writes<sizeof(crtc_order))crtc_order[crtc_writes]=i; crtc_writes++; }
}
static bool valid(void *ctx){(void)ctx;return !stale;}
static void drain(void *ctx){(void)ctx;}
static unsigned active_claims(void)
{ unsigned n=0;for(unsigned i=0;i<claim_count;i++)n+=claims[i].state!=RS_RELEASED;return n; }
#ifdef CHROME_DRI_KERNEL
int chrome_ums_kernel_main(void)
#else
int main(void)
#endif
{
    pixels=calloc(1,8u*1024*1024);assert(pixels);
    g_boot.display.vram_bytes=8u*1024*1024;
    struct fb_device fb={.present=true,.phys=0xe0000000,.mapped=pixels,
        .size=640*480*4,.pitch=640*4,.width=640,.height=480,.bpp=32,
        .red_pos=16,.red_size=8,.green_pos=8,.green_size=8,.blue_size=8};
    fb.handle=registry_claim(RES_MMIO,fb.phys,fb.phys+fb.size,"fbdev",false);
    fb.generation=claims[fb.handle].generation;assert(!registry_activate(fb.handle,fb.generation));
    struct uc_io io={NULL,io_read,io_write,indexed,now,drain,valid,indexed_write};
    struct uc_engine e={0};
    struct fb_device invalid=fb;invalid.bpp=0;
    assert(uc_ddx_start(&e,&functions[3],&invalid,&io,(uint8_t *)registers,8u*1024*1024)==-EINVAL);
    assert(e.cpu_safe && active_claims()==1 && !live_aliases && !reserved_windows);
    for(unsigned cycle=0;cycle<3;cycle++) {
        assert(!uc_ddx_start(&e,&functions[3],&fb,&io,(uint8_t *)registers,8u*1024*1024));
        assert(e.active && e.cpu_safe && e.ops.copy_rect && e.ops.fill_rect);
        assert((e.ops.capabilities(&e)&3)==3);
        assert(active_claims()>4); /* front borrows fbdev; VQ/sync/cursor have their own leases */
        /* This UMS mode saves VGA registers without requesting font memory.
         * Exercise its kernel VGA-window capability and failure separately. */
        void *vga=NULL;
        int vga_error=xddx_current->sv->map(NULL,XDDX_MAP_VGA,0xa0000,65536,&vga);
        assert(!vga_error && vga);
        xddx_current->sv->unmap(NULL,XDDX_MAP_VGA,vga,65536);
        void *again=NULL;
        assert(!xddx_current->sv->map(NULL,XDDX_MAP_VGA,0xa0000,65536,&again) && again==vga);
        xddx_current->sv->unmap(NULL,XDDX_MAP_VGA,again,65536);
        assert(e.ops.fill_rect(&e,&(struct fb_rect){0,0,4,4},0)==-EOPNOTSUPP);
        for(unsigned y=0;y<4;y++)for(unsigned x=0;x<4;x++)
            ((uint32_t *)pixels)[y*640+x]=0x12340000+y*4+x;
        assert(!e.ops.copy_rect(&e,&(struct fb_rect){0,0,4,4},8,8));
        for(unsigned y=0;y<4;y++)for(unsigned x=0;x<4;x++)
            assert(((uint32_t *)pixels)[(y+8)*640+x+8]==0x12340000+y*4+x);
        assert(!e.ops.sync(&e) && e.operations==1);
        /* Integration's resident-primary interface must still use the
         * actual complete DDX. Reserve rows beyond its BOs, leave a hole,
         * and check both copy directions, viewport registers and revocation. */
        uint32_t first=(xddx_fbman_end(xddx_current)+fb.pitch*8+fb.pitch-1)/fb.pitch;
        uint32_t last=first+fb.height;
        int resident=registry_claim(RES_MMIO,fb.phys+first*fb.pitch,fb.phys+last*fb.pitch,"unichrome-resident",false);
        assert(resident>=0 && !registry_activate(resident,claims[resident].generation));
        assert(e.ops.flip && e.ops.wait_vblank && e.ops.panic_home);
        assert(uc_ddx_resident_rows(&e,0,last)==-EINVAL);
        assert(!uc_ddx_resident_rows(&e,first,last));
        unsigned submitted=e.operations;
        assert(e.ops.copy_rect(&e,&(struct fb_rect){0,0,4,4},0,first-1)==-EINVAL);
        assert(e.ops.copy_rect(&e,&(struct fb_rect){0,(int32_t)fb.height-1,4,4},0,first)==-EINVAL);
        assert(e.ops.copy_rect(&e,&(struct fb_rect){0,(int32_t)first-1,4,4},0,0)==-EINVAL);
        assert(e.operations==submitted);
        assert(!e.ops.copy_rect(&e,&(struct fb_rect){0,0,4,4},0,first));
        for(unsigned y=0;y<4;y++)for(unsigned x=0;x<4;x++)
            assert(((uint32_t *)pixels)[(first+y)*640+x]==0x12340000+y*4+x);
        assert(!e.ops.copy_rect(&e,&(struct fb_rect){0,(int32_t)first,4,4},16,16));
        for(unsigned y=0;y<4;y++)for(unsigned x=0;x<4;x++)
            assert(((uint32_t *)pixels)[(y+16)*640+x+16]==0x12340000+y*4+x);
        assert(e.ops.flip(&e,first-1,false)==-EINVAL && e.ops.flip(&e,first+1,false)==-EINVAL);
        resident_retrace=true;retrace_reads=0;
        assert(!e.ops.flip(&e,first,true) && retrace_reads>=2);
        uint32_t origin=crtc[0x0d]|(uint32_t)crtc[0x0c]<<8|(uint32_t)crtc[0x34]<<16|(uint32_t)(crtc[0x48]&31)<<24;
        assert(origin==first*fb.pitch/2);
        /* fx-chromerec Part 7 (review r4 finding 2): VIAAdjustFrame sets the
         * origin of both CRTCs; IGA2 in 8-byte units (via_display.c:2731),
         * which panic_home homes with the same register writes. */
        uint32_t origin2=(uint32_t)(crtc[0x62]>>1)|(uint32_t)crtc[0x63]<<7|(uint32_t)crtc[0x64]<<15|(uint32_t)(crtc[0xa3]&7)<<23;
        assert(origin2==first*fb.pitch/8);
        /* A refused resident return must stop display retirement before
         * CloseScreen/firmware restore, without releasing any BO or alias.
         * This callback models only the platform's refusal, never a
         * successful hardware stop or missing DDX operation. */
        unsigned kept_claims=active_claims(),kept_aliases=live_aliases;
        unsigned refusals=resident_return_refusals;
        e.ops.resident_release=refuse_resident_return;
        assert(uc_ddx_stop(&e)==-EBUSY && resident_return_refusals==refusals+1);
        assert(e.active && !e.quarantined && e.resident_first==first && e.resident_end==last);
        assert(active_claims()==kept_claims && live_aliases==kept_aliases);
        uint32_t retained_origin=crtc[0x0d]|(uint32_t)crtc[0x0c]<<8|
            (uint32_t)crtc[0x34]<<16|(uint32_t)(crtc[0x48]&31)<<24;
        assert(retained_origin==origin);
        e.ops.resident_release=NULL;
        assert(!e.ops.flip(&e,0,true));resident_retrace=false;
        assert(!uc_ddx_resident_rows(&e,0,0));
        assert(e.ops.copy_rect(&e,&(struct fb_rect){0,(int32_t)first,4,4},0,0)==-EINVAL);
        assert(e.ops.flip(&e,first,false)==-EINVAL);
        claims[resident].state=RS_QUIESCING;assert(!registry_release(resident,claims[resident].generation));
        /* Use the actual shared planner with an aperture much taller than
         * the upstream EXA range. A disjoint owner's live claim splits the
         * free space; the selected usable span must still be admitted by
         * the actual DDX, including its final row. */
        assert(e.resident_max_rows==2047);
        int obstacle=registry_claim(RES_MMIO,fb.phys+0x200000,fb.phys+0x210000,"resident-other-owner",false);
        assert(obstacle>=0 && !registry_activate(obstacle,claims[obstacle].generation));
        struct resident_heap planned={0};
        resident_heap_init(&planned,&fb,8u*1024*1024-65536,e.resident_max_rows,"unichrome-resident");
        uint32_t planned_first=0,planned_end=resident_heap_rows(&planned,&planned_first);
        assert(planned_end>planned_first+fb.height && planned_end<=2047);
        assert(planned_first*fb.pitch>=0x210000 && registry_valid(planned.claim,planned.generation));
        assert(!uc_ddx_resident_rows(&e,planned_first,planned_end));
        assert(!e.ops.copy_rect(&e,&(struct fb_rect){0,0,4,1},0,planned_end-1));
        assert(!e.ops.copy_rect(&e,&(struct fb_rect){0,(int32_t)planned_end-1,4,1},0,31));
        for(unsigned x=0;x<4;x++)assert(((uint32_t *)pixels)[31*640+x]==0x12340000+x);
        assert(!uc_ddx_resident_rows(&e,0,0));
        assert(!resident_heap_release(&planned,e.cpu_safe));resident_heap_destroy(&planned);
        claims[obstacle].state=RS_QUIESCING;assert(!registry_release(obstacle,claims[obstacle].generation));
        uint8_t before[8*8*4];
        for(unsigned y=0;y<8;y++)memcpy(before+y*32,pixels+y*fb.pitch,32);
        assert(!uc_ddx_probe(&e));
        for(unsigned y=0;y<8;y++)assert(!memcmp(before+y*32,pixels+y*fb.pitch,32));
        ScrnInfoPtr scrn=xddx_current->current->scrn;
        unsigned end=xddx_fbman_end(xddx_current);
        unsigned collision=(end+4095)&~4095u;
        int other=registry_claim(RES_MMIO,fb.phys+collision,fb.phys+8u*1024*1024,"unichrome-3d",false);
        assert(other>=0 && !registry_activate(other,claims[other].generation));
        /* Later Xv/EXA BOs must fail before publication, preserving every
         * pre-existing BO and the other engine's live heap reservation. */
        struct buffer_object *bo=drm_bo_alloc(scrn,8192,4096,TTM_PL_FLAG_VRAM);
        assert(!bo && !xddx_current->fault);
        claims[other].state=RS_QUIESCING;assert(!registry_release(other,claims[other].generation));
        bo=drm_bo_alloc(scrn,8192,4096,TTM_PL_FLAG_VRAM);assert(bo);
        drm_bo_free(scrn,bo);assert(!xddx_current->fault);
        stale=true;assert(e.ops.copy_rect(&e,&(struct fb_rect){0,0,1,1},2,2)<0);
        assert(active_claims()>4 && live_aliases);stale=false;
        /* Lease loss did not establish a hardware hang. The kernel's owner
         * still performs proven-stop teardown; never revokes live aliases. */
        assert(!uc_ddx_stop(&e));assert(active_claims()==1 && !live_aliases);
        e.quarantined=false;
        uc_ddx_module_release();assert(!reserved_windows);
    }
    assert(!uc_ddx_start(&e,&functions[3],&fb,&io,(uint8_t *)registers,8u*1024*1024));
    unsigned held=active_claims(),aliases=live_aliases;
    busy=true;assert(uc_ddx_stop(&e)<0);
    assert(active_claims()==held && live_aliases==aliases && e.quarantined && !e.cpu_safe);
    busy=false;assert(!uc_ddx_stop(&e));uc_ddx_module_release();
    assert(active_claims()==1 && !live_aliases && !reserved_windows);
    e.quarantined=false;
    for(unsigned cut=1;cut<=3;cut++) {
        fail_mapping=map_calls+cut;
        int error=uc_ddx_start(&e,&functions[3],&fb,&io,(uint8_t *)registers,8u*1024*1024);
        if(cut<=2)assert(error<0);
        else if(!error)assert(e.active); /* upstream VGA-save fallback */
        assert(map_calls>=fail_mapping);
        fail_mapping=0;
        assert(!uc_ddx_stop(&e));uc_ddx_module_release();
        assert(active_claims()==1 && !live_aliases && !reserved_windows);
        e.quarantined=false;
    }
    for(unsigned cut=1;cut<=7;cut++) {
        fail_claim=claim_calls+cut;
        int error=uc_ddx_start(&e,&functions[3],&fb,&io,(uint8_t *)registers,8u*1024*1024);
        fail_claim=0;
        /* Optional cursor allocation may fall back successfully. */
        if(!error)assert(e.active);
        assert(!uc_ddx_stop(&e));uc_ddx_module_release();
        assert(active_claims()==1 && !live_aliases && !reserved_windows);
        e.quarantined=false;
    }
    claims[fb.handle].state=RS_QUIESCING;
    assert(!registry_release(fb.handle,fb.generation));
    free(pixels);
    puts("OpenChrome kernel nomination: actual DDX Copy pixels, BO/VGA leases, live 3D heap exclusion, generation refusal, repeated teardown, busy-stop retention and allocation cuts PASS");
    return 0;
}
