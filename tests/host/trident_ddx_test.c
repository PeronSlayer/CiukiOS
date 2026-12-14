/* Whole upstream DDX on an indexed-register fixture. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <errno.h>
#include "trident_ddx_model.h"
static struct chip chip;
static const uint16_t ids[]={0x9880,0x9540,0x8400,0x8420,0x8500,0x8520,0x8600,0x8620,0x9910,0x8820,0x2100,0x2200};
static void failures(void)
{
    /* Every allocation in a normal generation, plus mapping refusal. */
    unsigned count=0;
    for(unsigned attempt=0;attempt<=count+1;attempt++) {
        chip_init(&chip,0x9880);
        uint8_t saved_cr[25]; memcpy(saved_cr,chip.cr,sizeof(saved_cr));
        chip.fail_alloc=attempt;
        struct xddx_services sv=chip_services(&chip);
        struct xddx_pci pci={.vendor=0x1023,.device=0x9880,.bar0=CHIP_BAR0,.primary=true,
            .bar={CHIP_BAR0,CHIP_BAR1},.bar_bytes={chip.vram_bytes,0x20000}};
        struct xddx *port=NULL;
        int e=trident_port_open(&pci,&sv,NULL,0,&port);
        struct xddx_layout l={16,16,1024}; struct xddx_mode m={800,600,60};
        if(!e) e=trident_port_enter(port,&l,&m);
        if(!attempt) count=chip.allocations;
        if(port) trident_port_destroy(port);
        assert(!chip.live_allocs);
        assert(!memcmp(saved_cr,chip.cr,sizeof(saved_cr)));
        assert(!chip.bad_access && !chip.bad_map);
        for(unsigned k=0;k<3;k++)assert(chip.maps[k]==chip.unmaps[k]);
        chip_free_all(&chip);
    }
    chip_init(&chip,0x9880); chip.fail_map=true;
    struct xddx_services sv=chip_services(&chip);
    struct xddx_pci pci={.vendor=0x1023,.device=0x9880,.bar0=CHIP_BAR0,.primary=true,
        .bar={CHIP_BAR0,CHIP_BAR1}};
    struct xddx *port=NULL;
    assert(!trident_port_open(&pci,&sv,NULL,0,&port));
    struct xddx_layout l={16,16,1024}; struct xddx_mode m={800,600,60};
    assert(trident_port_enter(port,&l,&m)<0);
    assert(!chip.commands);
    trident_port_destroy(port); assert(!chip.live_allocs); chip_free_all(&chip);
}
static void other_formats(void)
{
    /* Depth 15 uses 16-bit storage; packed 24-bit is upstream software-only. */
    for(unsigned n=0;n<sizeof(ids)/sizeof(*ids);n++) for(unsigned packed=0;packed<2;packed++) {
        chip_init(&chip,ids[n]);
        struct xddx_services sv=chip_services(&chip);
        struct xddx_pci pci={.vendor=0x1023,.device=ids[n],.bar0=CHIP_BAR0,.primary=true,
            .bar={CHIP_BAR0,CHIP_BAR1},.bar_bytes={chip.vram_bytes,0x20000}};
        struct xddx *port=NULL; assert(!trident_port_open(&pci,&sv,NULL,0,&port));
        struct xddx_layout l={packed?24:16,packed?24:15,1024};
        struct xddx_mode m={800,600,60};
        assert(!trident_port_enter(port,&l,&m));
        struct trident_info info; trident_port_info(port,&info);
        assert(info.state==XDDX_ACTIVE && info.bpp==l.bpp && info.depth==l.depth);
        assert(info.pitch_bytes==1024*l.bpp/8 && info.accel==!packed);
        int e=trident_port_fill(port,3,5,9,7,0x1234);
        assert(e==(packed?-EOPNOTSUPP:0));
        if(!packed) assert(pixel_read(&chip,3,5,info.pitch_bytes,2)==0x1234);
        assert(!trident_port_leave(port));
        trident_port_destroy(port);
        assert(!chip.live_allocs && !chip.bad_map && !chip.bad_access);
        chip_free_all(&chip);
    }
}
static void timeouts_and_panels(void)
{
    const uint16_t devices[]={0x9880,0x8820,0x2100,0x9880};
    for(unsigned n=0;n<4;n++) {
        chip_init(&chip,devices[n]);
        if(n && n<3) chip.gr[0x33]=0x10; /* active TFT panel */
        struct xddx_services sv=chip_services(&chip);
        struct xddx_pci pci={.vendor=0x1023,.device=devices[n],.bar0=CHIP_BAR0,.primary=true,
            .bar={CHIP_BAR0,CHIP_BAR1}};
        struct xddx *port=NULL; assert(!trident_port_open(&pci,&sv,NULL,0,&port));
        struct xddx_layout l={16,16,1024}; struct xddx_mode m={800,600,60};
        assert(!trident_port_enter(port,&l,&m));
        if(n && n<3) { struct trident_info info; trident_port_info(port,&info); assert(info.panel); }
        chip.hang_engine=true; chip.freeze_clock=n==3;
        uint64_t before=chip.now_us;
        assert(trident_port_fill(port,0,0,8,8,1)==-ETIMEDOUT);
        assert(chip.now_us-before<(n==3?1100000u:600000u));
        assert(trident_port_fault(port));
        unsigned commands=chip.commands;
        assert(trident_port_copy(port,0,0,8,8,8,8)==-ETIMEDOUT && chip.commands==commands);
        chip.hang_engine=false;
        (void)trident_port_leave(port);
        if(n && n<3) assert(chip.gr[0x33]==0x10 && chip.gr[0x52]==0x30);
        trident_port_destroy(port); assert(!chip.live_allocs); chip_free_all(&chip);
    }
}
static void exa_modes(void)
{
    const uint16_t devices[]={0x9880,0x9540,0x2100,0x2200};
    for(unsigned n=0;n<4;n++) {
        chip_init(&chip,devices[n]);
        struct xddx_services sv=chip_services(&chip);
        struct xddx_pci pci={.vendor=0x1023,.device=devices[n],.bar0=CHIP_BAR0,.primary=true,
            .bar={CHIP_BAR0,CHIP_BAR1}};
        struct xddx *port=NULL; const struct xddx_option option={"AccelMethod","EXA"};
        assert(!trident_port_open(&pci,&sv,&option,1,&port));
        struct xddx_layout l={16,16,1024}; struct xddx_mode m={800,600,60};
        assert(!trident_port_enter(port,&l,&m));
        assert(!trident_port_fill(port,8,9,16,12,0xabcd));
        assert(pixel_read(&chip,8,9,2048,2)==0xabcd);
        assert(!trident_port_copy(port,8,9,32,40,16,12));
        assert(pixel_read(&chip,32,40,2048,2)==0xabcd);
        uint8_t bits[8]={0};
        assert(trident_port_pattern(port,0,0,8,8,bits,1,2)==-EOPNOTSUPP);
        assert(trident_port_expand(port,0,0,8,8,bits,1,1,2)==-EOPNOTSUPP);
        assert(!trident_port_leave(port));
        assert(!trident_port_enter(port,&l,&m));
        trident_port_destroy(port); assert(!chip.live_allocs && !chip.bad_access); chip_free_all(&chip);
    }
}
static void resident_frames(void)
{
    for(unsigned n=0;n<sizeof(ids)/sizeof(*ids);n++) {
        chip_init(&chip,ids[n]);struct xddx_services sv=chip_services(&chip);
        struct xddx_pci pci={.vendor=0x1023,.device=ids[n],.bar0=CHIP_BAR0,.primary=true,
            .bar={CHIP_BAR0,CHIP_BAR1},.bar_bytes={chip.vram_bytes,0x20000}};
        struct xddx *p=NULL;assert(!trident_port_open(&pci,&sv,NULL,0,&p));
        struct xddx_layout l={16,16,1024};struct xddx_mode m={640,480,60};
        assert(!trident_port_enter(p,&l,&m));
        /* PreInit keeps a virtual framebuffer covering every valid mode,
         * which can already include row512. Heap ownership is enforced by
         * the kernel adapter, while this raw port's flip requires explicit
         * admission even inside that larger donor virtual framebuffer. */
        unsigned rejected=chip.commands;
        assert(trident_port_fill(p,0,32767,8,4,0x55aa)==-EINVAL && chip.commands==rejected);
        assert(trident_port_adjust_frame(p,512)==-EINVAL);
        assert(!trident_port_resident_rows(p,1536));
        assert(!trident_port_fill(p,0,512,8,4,0x55aa));
        assert(pixel_read(&chip,3,514,2048,2)==0x55aa);
        assert(!trident_port_copy(p,0,512,2,513,6,3));
        assert(!trident_port_copy(p,2,513,0,0,6,3));
        assert(pixel_read(&chip,5,2,2048,2)==0x55aa);
        unsigned before=chip.commands;
        assert(trident_port_fill(p,0,1535,8,2,0)==-EINVAL && chip.commands==before);
        assert(!trident_port_adjust_frame(p,512));
        assert(chip.cr[0x0c]==0 && chip.cr[0x0d]==0 && (chip.cr[0x27]&7)==2);
        trident_port_home(p);assert(!(chip.cr[0x1e]&0x20) && !(chip.cr[0x27]&7));
        assert(!trident_port_wait_vblank(p));
        chip.no_retrace=true;chip.freeze_clock=true;
        assert(trident_port_wait_vblank(p)==-ETIMEDOUT);
        chip.no_retrace=chip.freeze_clock=false;
        assert(!trident_port_resident_rows(p,0));
        assert(trident_port_adjust_frame(p,512)==-EINVAL);
        assert(!trident_port_leave(p));trident_port_destroy(p);
        assert(!chip.live_allocs && !chip.bad_map && !chip.bad_access);chip_free_all(&chip);
    }
}
int main(void)
{
    for(unsigned n=0;n<sizeof(ids)/sizeof(*ids);n++) for(unsigned bits=8;bits<=32;bits*=2) {
        chip_init(&chip,ids[n]);
        struct xddx_services sv=chip_services(&chip);
        struct xddx_pci pci={.vendor=0x1023,.device=ids[n],.bar0=CHIP_BAR0,.primary=true,
            .bar={CHIP_BAR0,CHIP_BAR1},.bar_bytes={chip.vram_bytes,0x20000}};
        struct xddx *port=NULL;
        assert(!trident_port_open(&pci,&sv,NULL,0,&port));
        struct xddx_layout l={bits,bits==32?24:bits,1024};
        struct xddx_mode mode={800,600,60};
        int e=trident_port_enter(port,&l,&mode);
        if(e) { fprintf(stderr,"enter %04x %u = %d, fault=%s badmap=%u\n",ids[n],bits,e,trident_port_fault(port),chip.bad_map); return 1; }
        struct trident_info info; trident_port_info(port,&info);
        assert(info.state==XDDX_ACTIVE && info.bpp==bits && info.pitch_bytes==1024*bits/8);
        assert(info.accel && info.solid_fill);
        assert(!trident_port_fill(port,3,5,9,7,0x12345678));
        assert(!trident_port_copy(port,3,5,12,14,9,7));
        assert(chip.commands>=2);
        uint32_t expected=0x12345678u & (bits==8?0xffu:bits==16?0xffffu:~0u);
        assert(pixel_read(&chip,3,5,info.pitch_bytes,bits/8)==expected);
        assert(pixel_read(&chip,20,20,info.pitch_bytes,bits/8)==expected);
        assert(pixel_read(&chip,21,20,info.pitch_bytes,bits/8)==0);
        static const uint8_t pattern[8]={0x80,0x40,0x20,0x10,8,4,2,1};
        assert(!trident_port_pattern(port,96,96,16,16,pattern,0x11,0x22));
        assert(pixel_read(&chip,96,96,info.pitch_bytes,bits/8)==0x11);
        assert(pixel_read(&chip,97,96,info.pitch_bytes,bits/8)==0x22);
        assert(!trident_port_sync(port));
        for(int d=0;d<4;d++) { assert(!trident_port_dpms(port,d)); assert((chip.gr[0x23]&3)==(unsigned)d); }
        assert(!trident_port_dpms(port,0));
        /* fx-e500cursor round 2: the image pointer the glue checks against its
         * mapped page is FbBase + CursorOffset, at the top page (3FE000h when
         * the pre-E4 clamp applies) */
        if(info.hw_cursor) {
            uint32_t top=chip.vram_bytes-4096;
            assert(info.cursor_offset==top || (info.cursor_offset==0x3fe000u && top>=0x3ff000u));
            assert((const volatile uint8_t *)info.cursor_image==chip.vram+info.cursor_offset);
        } else assert(!info.cursor_image);
        if(info.hw_cursor) {
            uint8_t source[512]={1},mask[512]={255};
            assert(!trident_port_cursor_image(port,source,mask));
            assert(!trident_port_cursor_colors(port,0x123456,0xabcdef));
            assert(!trident_port_cursor_move(port,-2,7));
            assert(!trident_port_cursor_show(port,true));
        }
        assert(info.hw_cursor == !(ids[n]>=0x8400 && ids[n]<=0x8620));
        uint8_t cr[25]; /* Original CRTC mode is all-zero except CR1F strap. */
        memset(cr,0,sizeof(cr)); cr[0x11]=0x80;
        assert(!trident_port_leave(port));
        for(unsigned k=0;k<sizeof(cr);k++) if(chip.cr[k]!=cr[k]) fprintf(stderr,"cr%02x=%02x expected%02x\n",k,chip.cr[k],cr[k]);
        assert(!memcmp(chip.cr,cr,sizeof(cr)));
        assert(!trident_port_enter(port,&l,&mode));
        assert(!trident_port_leave(port));
        trident_port_destroy(port);
        assert(!chip.live_allocs && !chip.bad_map && !chip.bad_access);
        for(unsigned k=0;k<3;k++) assert(chip.maps[k]==chip.unmaps[k]);
        for(unsigned k=0;k<4096;k++) assert(chip.vram[chip.vram_bytes+k]==0xa5);
        printf("%04x %u %016llx\n",ids[n],bits,(unsigned long long)chip.digest);
        fprintf(stderr,"trident %04x %u: PASS\n",ids[n],bits);
        chip_free_all(&chip);
    }
    failures(); other_formats(); exa_modes(); timeouts_and_panels(); resident_frames();
    fprintf(stderr,"trident DDX port: PASS\n");
    return 0;
}
