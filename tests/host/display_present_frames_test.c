#include "boot_buffers_fixture.h"
/* fx-swpresent: the production lease copy present (core/display_present.c)
 * through the production fbdev/swdib writer and the existing display service
 * fixture (display_test.c). Pixels are compared with the cvp_surface_blit
 * reference for 32 and 16 bpp scanouts, odd widths, pitch padding, every
 * source format, scales 1-3, gamma, palette and partial damage. Per frame it
 * counts lease and presenter lock holds, user reads and bytes, and write
 * drains; --bench prints host cycles per 640x480x32 frame.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_PRESENT_MODE_TEST
#define main display_existing_main
#include "display_test.c"
#undef main
#include <time.h>
#include <ciuki/win32.h>
#include <ciuki/present_abi.h>
#include <ciuki/selftest.h>
#include <ciuki/accel.h>

/* Host pages for the kernel's pmm tokens; P2V is redefined for the
 * included production file only. */
static uint8_t host_pages[8][4096] __attribute__((aligned(4096)));
static unsigned pages_out;
/* fx-gamesquit item 5: the screen read-backs' contiguous pages (one exact
 * heap block, so ASan sees any access past it) and their user buffer, only
 * while the indexed capture check has set capture_user. */
#define CAPTURE_TOKEN 0x100000u
#define CAPTURE_USER 0x2000000u
static uint8_t *contig_block, *capture_user;
static unsigned contig_pages, contig_freed, contig_last;
static uint32_t capture_user_bytes;
static void *host_p2v(uint32_t page)
{
    if (page>=CAPTURE_TOKEN) {
        assert(contig_block && page-CAPTURE_TOKEN<contig_pages*4096u);
        return contig_block+(page-CAPTURE_TOKEN);
    }
    assert(page && page<=8*4096 && !(page&4095)); return host_pages[page/4096-1];
}
uint32_t pmm_alloc(void) { for (unsigned i=0;i<8;i++) if (!(pages_out&(1u<<i))) { pages_out|=1u<<i; return (i+1)*4096; } return 0; }
void pmm_free(uint32_t page)
{
    if (page>=CAPTURE_TOKEN) {
        assert(contig_block && !((page-CAPTURE_TOKEN)&4095) && page-CAPTURE_TOKEN<contig_pages*4096u);
        if (++contig_freed==contig_pages) { free(contig_block); contig_block=0; contig_pages=contig_freed=0; }
        return;
    }
    unsigned i=page/4096-1; assert(page && i<8 && (pages_out&(1u<<i))); pages_out&=~(1u<<i);
}
uint32_t pmm_alloc_contig(uint32_t pages)
{
    if (!capture_user) return 0;
    assert(!contig_block && pages);
    contig_block=malloc((size_t)pages*4096); assert(contig_block);
    contig_pages=pages; contig_freed=0; contig_last=pages;
    return CAPTURE_TOKEN;
}

/* User memory: the fixture's own 1 KiB copy_from_user window below
 * USER_BASE (palette records), the frame buffer at USER_BASE. */
#define USER_BASE 0x400000u
static uint8_t user_frame[1024*768*4+4096];
static unsigned reads, read_bytes, pins_live;
int ua_pin(struct uaddr *u,struct ua_pin *pin,uint32_t base,uint32_t n,bool write)
{
    (void)u;(void)pin;(void)write;
    if (base>=CAPTURE_USER) {
        if (!capture_user || base-CAPTURE_USER>capture_user_bytes || n>capture_user_bytes-(base-CAPTURE_USER)) return -EFAULT;
        pins_live++; *pin=(struct ua_pin){.base=base,.end=base+n,.prepared_end=(base+n+4095)&~4095u}; return 0;
    }
    if (base<USER_BASE ? base>sizeof(user) || n>sizeof(user)-base :
        base-USER_BASE>sizeof(user_frame) || n>sizeof(user_frame)-(base-USER_BASE)) return -EFAULT;
    pins_live++; *pin=(struct ua_pin){.base=base,.end=base+n,.prepared_end=(base+n+4095)&~4095u}; return 0;
}
void ua_unpin(struct uaddr *u,struct ua_pin *pin) { (void)u;(void)pin; assert(pins_live); pins_live--; }
/* fx-hlplay round 2: direct-map views of pinned frame bytes, contiguous to
 * the next 4 KiB page of the user address, as the production uaddr gives. */
static unsigned views, view_bytes;
const void *ua_pinned_view(struct uaddr *u,const struct ua_pin *pin,uint32_t va,uint32_t *bytes)
{
    (void)u;
    assert(pins_live && va>=USER_BASE && va>=pin->base && va<pin->end);
    uint32_t n=4096-(va&4095u);
    if (n>pin->end-va) n=pin->end-va;
    views++; *bytes=n;
    return user_frame+(va-USER_BASE);
}
int ua_read(const struct uaddr *u,void *out,uint32_t base,uint32_t n)
{
    (void)u;
    if (base<USER_BASE || base-USER_BASE>sizeof(user_frame) || n>sizeof(user_frame)-(base-USER_BASE)) return -EFAULT;
    reads++; read_bytes+=n; memcpy(out,user_frame+(base-USER_BASE),n); return 0;
}
int ua_write(const struct uaddr *u,uint32_t dst,const void *src,uint32_t n)
{
    (void)u;
    if (!capture_user || dst<CAPTURE_USER || dst-CAPTURE_USER>capture_user_bytes || n>capture_user_bytes-(dst-CAPTURE_USER))
        return -EFAULT;
    memcpy(capture_user+(dst-CAPTURE_USER),src,n); return 0;
}
static struct proc_thread capture_thread={.process=&desktop};
struct proc_thread *proc_thread_for(const struct task *task) { (void)task; return &capture_thread; }
static unsigned preempts;
void kpreempt_point(void) { preempts++; }
bool w32_service_desktop_client(struct process *p,uint32_t pid) { return p==&desktop && pid==other.pid; }
bool channel_connected(const struct process *a,const struct process *b) { (void)a;(void)b; return false; }
gen_t gen_alloc(void) { return ++generation; }

#undef P2V
#define P2V(p) host_p2v(p)
#include "../../src/kernel/core/display_present.c"

static unsigned lease_locks, presenter_locks;
static void observe(struct kmutex *m) { if (m==&lease_lock) lease_locks++; else if (m==&presenter) presenter_locks++; }
static struct proc_thread desk_thread={.process=&desktop}, game_thread={.process=&other};
static struct ciuki_w32_display_args held;
static uint8_t *expected;
static size_t expected_size;

static uint16_t lease_extra; /* fx-hlplay round 3: 0x110, the RGB555 mode */
static uint32_t lease_first; /* fx-hlplay round 4: W32_DISPLAY_GRANT_NATIVE16 */
static void lease_mode(uint16_t mode, struct ciuki_present_surface s, unsigned scale)
{
    fixture();
    g_boot.display.mode_count=3;
    g_boot.display.modes[2]=(struct ciuki_boot_display_mode){0x112,640,480,32,2576,1,0};
    if (lease_extra) {
        /* fx-ddraw8: 0x105 is the fixture's 640x480x8 packed mode (pitch 640). */
        g_boot.display.modes[3]=lease_extra==0x105 ? (struct ciuki_boot_display_mode){0x105,640,480,8,640,1,0} :
            (struct ciuki_boot_display_mode){lease_extra,640,480,16,1296,1,0};
        g_boot.display.mode_count=4;
    }
    desktop.state=other.state=PROC_LIVE; other.personality=PROC_WIN32;
    held=(struct ciuki_w32_display_args){.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=mode,.scale=scale,.surface=s,
        .first=lease_first};
    assert(ciuki_w32_display_record_valid(&held));
    assert(!w32_display_call(&desk_thread,&held) && !held.error && held.result);
    const struct fb_device *f=fbdev_get();
    assert(f->present && f->mapped);
    size_t size=(size_t)f->pitch*f->height;
    if (size>expected_size) { free(expected); expected=calloc(1,size); assert(expected); expected_size=size; }
    memset(expected,0,size);
    /* A stale desktop image under the lease: every byte must be rewritten. */
    memset(f->mapped,0xa5,size);
}
static void unlease(void)
{
    struct ciuki_w32_display_args a=held; a.action=W32_DISPLAY_REVOKE;
    assert(!w32_display_call(&desk_thread,&a) && !a.error && !display_present_active());
    assert(!pins_live && !pages_out && !frame_running);
}
static int present(uint32_t first, uint32_t count)
{
    g_ticks+=25; /* past the 60 Hz pacing deadline and one 50 Hz refresh with its 1 ms tick margin */
    struct ciuki_w32_display_args q={.action=W32_DISPLAY_FRAME,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=USER_BASE,.first=first,.count=count};
    w32_display_call(&game_thread,&q);
    assert(!pins_live && !pages_out && !frame_running && !game_thread.cleanup);
    return (int)q.error;
}
static cvp_format target(void)
{
    const struct fb_device *f=fbdev_get();
    return (cvp_format){.pitch=f->pitch,.width=(uint16_t)f->width,.height=(uint16_t)f->height,
        .bytes=f->bpp/8,.red_size=f->red_size,.red_pos=f->red_pos,.green_size=f->green_size,
        .green_pos=f->green_pos,.blue_size=f->blue_size,.blue_pos=f->blue_pos};
}
/* Reference image of the surface, limited to clip (NULL: whole screen). */
static void reference(const cvp_rect *clip)
{
    cvp_format f=target();
    assert(!cvp_surface_blit(&held.surface,user_frame,palette,&gamma,&f,held.scale,clip,expected,expected_size));
}
/* fx-hlplay round 3: a scanout's reserved bits (VBE RsvdFieldPosition: byte 3
 * of x8r8g8b8, bit 15 of x1r5g5b5) are not part of the picture; the direct
 * copy leaves the program's spare bits there, the conversion clears them. */
static uint8_t reserved_bits(const struct fb_device *f, unsigned x)
{ return f->bpp==32 && x%4==3 ? 0xff : f->bpp==16 && f->red_pos==10 && x%2==1 ? 0x80 : 0; }
static void same(const char *what)
{
    const struct fb_device *f=fbdev_get();
    for (unsigned y=0;y<f->height;y++)
        if (memcmp(f->mapped+(size_t)y*f->pitch,expected+(size_t)y*f->pitch,(size_t)f->width*(f->bpp/8))) {
            for (unsigned x=0;x<f->width*(f->bpp/8);x++)
                if ((f->mapped[(size_t)y*f->pitch+x]^expected[(size_t)y*f->pitch+x])&~reserved_bits(f,x)) {
                    printf("FAIL %s: row %u byte %u got %02x expected %02x (%ux%ux%u pitch %u)\n",what,y,x,
                           f->mapped[(size_t)y*f->pitch+x],expected[(size_t)y*f->pitch+x],f->width,f->height,f->bpp,f->pitch);
                    exit(1);
                }
        }
}
static uint32_t seed=0x12345678;
static uint32_t rnd(void) { seed^=seed<<13; seed^=seed>>17; seed^=seed<<5; return seed; }
static void fill_source(void) { for (size_t i=0;i<held.surface.size;i++) user_frame[i]=(uint8_t)rnd(); }
static cvp_rect damage_rect(unsigned x, unsigned y, unsigned w, unsigned h)
{
    const struct fb_device *f=fbdev_get();
    unsigned n=held.scale, ox=(f->width-held.surface.width*n)/2, oy=(f->height-held.surface.height*n)/2;
    return (cvp_rect){(int)(ox+x*n),(int)(oy+y*n),(int)(ox+(x+w)*n),(int)(oy+(y+h)*n)};
}
static uint32_t pack(unsigned a, unsigned b) { return a<<16|b; }

/* fx-wormsmatch round 2: PALETTE answers seen, [0] result=1 (a converting
 * scanout), [1] W32_DISPLAY_PALETTE_SHOWN (an indexed one). */
static unsigned palette_answers[2];
static void formats(void)
{
    static const uint16_t modes[]={0x112,0x111,0x118};
    static const unsigned widths[]={333,217,640,1};
    unsigned cases=0, scaled=0;
    reads=0;
    for (unsigned m=0;m<3;m++) for (unsigned format=1;format<=4;format++) for (unsigned n=1;n<=3;n++)
    for (unsigned wi=0;wi<4;wi++) {
        unsigned bytes=cvp_surface_bytes(format), w=widths[wi], h=wi==3 ? 1 : 151+wi*40;
        unsigned screen_w=modes[m]==0x118 ? 1024 : 640, screen_h=modes[m]==0x118 ? 768 : 480;
        if (w*n>screen_w || h*n>screen_h) continue;
        unsigned pitch=w*bytes+(wi&1 ? 7 : 0);
        struct ciuki_present_surface s={w,h,pitch,pitch*(h-1)+w*bytes,format};
        lease_mode(modes[m],s,n);
        assert(held.scale==n);
        fill_source();
        if (format==CIUKI_PRESENT_INDEX8) {
            /* 256 entries through the production PALETTE call. */
            for (unsigned i=0;i<256;i++) { uint32_t c=rnd(); memcpy(user+i*4,&c,4); }
            struct ciuki_w32_display_args q={.action=W32_DISPLAY_PALETTE,.pid=other.pid,.token=held.token,
                .generation=held.generation,.address=0,.first=0,.count=256};
            w32_display_call(&game_thread,&q); assert(!q.error);
            /* fx-wormsmatch round 2: a converting scanout needs the next (whole) frame. */
            assert(q.result==(fbdev_get()->bpp==8 ? W32_DISPLAY_PALETTE_SHOWN : 1u));
            palette_answers[fbdev_get()->bpp==8]++;
        }
        if (n==2) for (unsigned i=0;i<256;i++) { /* non-identity gamma, set like GAMMA does */
            gamma.red[i]=(uint16_t)((255-i)*257); gamma.green[i]=(uint16_t)(i*200); gamma.blue[i]=(uint16_t)((i*i)&0xffff);
        }
        assert(!present(0,0)); reference(NULL); same("full frame");
        /* fx-hlplay round 4: scales 2-3 and odd pitches from the pinned pages. */
        assert(!reads && record.path && strncmp(record.path,"copy",4));
        if (n>1) { assert(!strcmp(record.path,"convert")); scaled++; }
        /* Partial damage: only the rectangle changes on the scanout. */
        if (w>=3 && h>=3) {
            unsigned dx=w/3, dy=h/3, dw=w/2, dh=h/2;
            if (dx+dw>w) dw=w-dx;
            if (dy+dh>h) dh=h-dy;
            fill_source();
            assert(!present(pack(dy,dx),pack(dh,dw)));
            cvp_rect r=damage_rect(dx,dy,dw,dh); reference(&r); same("damage");
            /* Outside the surface: refused, nothing written. */
            assert(present(pack(0,w-1),pack(1,2))==EINVAL);
            assert(present(pack(h,0),pack(1,1))==EINVAL);
            assert(present(pack(0,0),pack(0,1))==EINVAL);
            same("refused damage");
        }
        assert(!reads);
        unlease(); cases++;
        for (unsigned i=0;i<256;i++) gamma.red[i]=gamma.green[i]=gamma.blue[i]=(uint16_t)(i*257);
    }
    assert(scaled && !reads);
    printf("PASS fx-swpresent pixels: %u leases (1024x768x32 pitch 4112, 640x480x32 pitch 2576, 640x480x16 pitch 1296; "
           "4 formats, scales 1-3, odd widths, pitch padding, gamma, palette) equal cvp_surface_blit, full and damaged; "
           "no user read (%u scaled leases convert from the pinned pages)\n",cases,scaled);
}

/* fx-hlplay round 2: an RGB565 surface on the RGB565 mode at scale 1 with
 * identity gamma is written from the pinned pages: no ua_read, no band
 * conversion, and the scanout equals the reference. Any other case keeps the
 * band path: gamma, scaling, an odd address or pitch, a border. */
static void direct_frames(void)
{
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
    lease_mode(0x111,s,1); fill_source();
    reads=views=0;
    assert(!present(0,0)); reference(NULL); same("direct whole frame");
    assert(!reads && views>=480 && !strcmp(record.path,"direct"));
    fill_source(); reads=views=0;
    assert(!present(pack(37,101),pack(203,333)));
    cvp_rect r=damage_rect(101,37,333,203); reference(&r); same("direct damage");
    assert(!reads && views>=203 && !strcmp(record.path,"direct-damage"));
    /* Damage that crosses user pages mid-row (pitch 1280: every third row). */
    fill_source(); reads=views=0;
    assert(!present(pack(0,1),pack(480,639)));
    r=damage_rect(1,0,639,480); reference(&r); same("direct page-crossing rows");
    assert(!reads && views>480);
    for (unsigned i=0;i<256;i++) { gamma.red[i]=(uint16_t)((255-i)*257); gamma.green[i]=gamma.blue[i]=(uint16_t)(i*257); }
    fill_source(); reads=views=0;
    assert(!present(0,0)); reference(NULL); same("gamma converts from the pinned pages");
    assert(!reads && views>=480 && !strcmp(record.path,"convert"));
    fill_source(); reads=views=0;
    assert(!present(pack(0,1),pack(480,639))); r=damage_rect(1,0,639,480); reference(&r); same("gamma damage");
    assert(!reads && views>480 && !strcmp(record.path,"convert-damage"));
    for (unsigned i=0;i<256;i++) gamma.red[i]=gamma.green[i]=gamma.blue[i]=(uint16_t)(i*257);
    unlease();
    /* Odd pitch (an unaligned row start) and a centred border: fx-hlplay
     * round 4 reads it from the pinned pages too; a row crossing a page is
     * gathered, a pixel split by the page boundary is assembled. */
    struct ciuki_present_surface odd={320,200,641,641*199+640,CIUKI_PRESENT_RGB565};
    lease_mode(0x111,odd,1); fill_source(); reads=views=0;
    assert(!present(0,0)); reference(NULL); same("odd pitch with border");
    assert(!reads && views>=200 && !strcmp(record.path,"convert"));
    fill_source(); reads=views=0;
    assert(!present(pack(10,10),pack(20,30))); r=damage_rect(10,10,30,20); reference(&r); same("odd pitch damage");
    assert(!reads && views>=20 && !strcmp(record.path,"direct-damage"));
    unlease();
    /* The whole screen at an odd pitch goes direct: pieces end on whole
     * pixels and the split pixels come from two pages. */
    struct ciuki_present_surface odd_full={640,480,1283,1283*479+1280,CIUKI_PRESENT_RGB565};
    lease_mode(0x111,odd_full,1); fill_source(); reads=views=0;
    assert(!present(0,0)); reference(NULL); same("odd pitch direct");
    assert(!reads && views>480 && !strcmp(record.path,"direct"));
    fill_source(); reads=views=0;
    assert(!present(pack(1,3),pack(470,600))); r=damage_rect(3,1,600,470); reference(&r); same("odd pitch direct damage");
    assert(!reads && !strcmp(record.path,"direct-damage"));
    unlease();
    struct ciuki_present_surface odd32={640,480,2563,2563*479+2560,CIUKI_PRESENT_XRGB8888};
    lease_mode(0x112,odd32,1); fill_source(); reads=views=0;
    assert(!present(0,0)); reference(NULL); same("odd pitch direct 32");
    assert(!reads && !strcmp(record.path,"direct"));
    unlease();
    struct ciuki_present_surface small={320,200,640,640*200,CIUKI_PRESENT_RGB565};
    lease_mode(0x111,small,1); fill_source(); reads=views=0;
    assert(!present(0,0)); reference(NULL); same("border frame");
    assert(!reads && views>=200 && !strcmp(record.path,"convert")); /* the border is cleared in the band */
    fill_source(); reads=views=0;
    assert(!present(pack(10,10),pack(20,30))); r=damage_rect(10,10,30,20); reference(&r); same("inner damage");
    assert(!reads && views==20); /* damage inside the surface: direct */
    unlease();
    /* fx-hlplay round 3: every layout. Mode 0x110 is 640x480 RGB555. */
    static const struct { uint16_t mode; unsigned format; bool gamma; const char *path; } cases[]={
        {0x112,CIUKI_PRESENT_XRGB8888,false,"direct"},   /* 32-bit lease */
        {0x112,CIUKI_PRESENT_XRGB8888,true,"convert"},
        {0x112,CIUKI_PRESENT_RGB565,false,"convert"},
        {0x110,CIUKI_PRESENT_XRGB1555,false,"direct"},   /* RGB555 mode */
        {0x110,CIUKI_PRESENT_RGB565,false,"convert"},
        {0x110,CIUKI_PRESENT_XRGB1555,true,"convert"},
        {0x111,CIUKI_PRESENT_XRGB1555,false,"convert"},
        {0x111,CIUKI_PRESENT_INDEX8,false,"convert"},
        {0x111,CIUKI_PRESENT_XRGB8888,false,"convert"},
    };
    for (unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        unsigned sb=cvp_surface_bytes(cases[i].format);
        struct ciuki_present_surface t={640,480,640*sb,640*480*sb,cases[i].format};
        lease_extra=0x110;
        lease_mode(cases[i].mode,t,1);
        lease_extra=0;
        const struct fb_device *f=fbdev_get();
        assert(f->mode_id==cases[i].mode);
        if (cases[i].mode==0x110) assert(f->red_pos==10 && f->green_size==5);
        if (cases[i].format==CIUKI_PRESENT_INDEX8) {
            for (unsigned k=0;k<256;k++) { uint32_t c=rnd(); memcpy(user+k*4,&c,4); }
            struct ciuki_w32_display_args q={.action=W32_DISPLAY_PALETTE,.pid=other.pid,.token=held.token,
                .generation=held.generation,.address=0,.first=0,.count=256};
            w32_display_call(&game_thread,&q); assert(!q.error);
            assert(q.result==(fbdev_get()->bpp==8 ? W32_DISPLAY_PALETTE_SHOWN : 1u)); /* fx-wormsmatch round 2 */
            palette_answers[fbdev_get()->bpp==8]++;
        }
        if (cases[i].gamma) for (unsigned k=0;k<256;k++) {
            gamma.red[k]=(uint16_t)((255-k)*257); gamma.green[k]=(uint16_t)(k*200); gamma.blue[k]=(uint16_t)((k*k)&0xffff);
        }
        fill_source(); reads=views=0;
        assert(!present(0,0)); reference(NULL); same(cases[i].path);
        assert(!reads && views>=480 && !strcmp(record.path,cases[i].path));
        fill_source(); reads=views=0;
        assert(!present(pack(37,101),pack(203,333)));
        r=damage_rect(101,37,333,203); reference(&r); same("damage");
        char damaged[32]; snprintf(damaged,sizeof(damaged),"%s-damage",cases[i].path);
        assert(!reads && views>=203 && !strcmp(record.path,damaged));
        unlease();
        for (unsigned k=0;k<256;k++) gamma.red[k]=gamma.green[k]=gamma.blue[k]=(uint16_t)(k*257);
    }
    puts("PASS fx-hlplay direct present: RGB565/XRGB1555/XRGB8888 on their own mode layout at scale 1 go from the pinned pages "
         "at any pitch (no user read, no band conversion); gamma, RGB565 on the RGB555 mode, palettes, borders and scales 2-3 "
         "convert from the pinned pages (no user read); pixels equal cvp_surface_blit");
}

/* fx-hlplay round 4: GRANT with W32_DISPLAY_GRANT_NATIVE16 leases the
 * mode's own 16-bit layout: XRGB1555 on the 5:5:5 mode 0x110 (direct, no
 * conversion), RGB565 on 0x111, whatever 16-bit format was asked; 8- and
 * 32-bit sources and grants without the flag keep their format. */
static void native16(void)
{
    static const struct { uint16_t mode; unsigned asked, first, granted; const char *path; } cases[]={
        {0x110,CIUKI_PRESENT_RGB565,W32_DISPLAY_GRANT_NATIVE16,CIUKI_PRESENT_XRGB1555,"direct"},
        {0x110,CIUKI_PRESENT_XRGB1555,W32_DISPLAY_GRANT_NATIVE16,CIUKI_PRESENT_XRGB1555,"direct"},
        {0x111,CIUKI_PRESENT_XRGB1555,W32_DISPLAY_GRANT_NATIVE16,CIUKI_PRESENT_RGB565,"direct"},
        {0x111,CIUKI_PRESENT_RGB565,W32_DISPLAY_GRANT_NATIVE16,CIUKI_PRESENT_RGB565,"direct"},
        {0x110,CIUKI_PRESENT_RGB565,0,CIUKI_PRESENT_RGB565,"convert"},          /* old desktops */
        {0x112,CIUKI_PRESENT_XRGB8888,W32_DISPLAY_GRANT_NATIVE16,CIUKI_PRESENT_XRGB8888,"direct"},
        {0x110,CIUKI_PRESENT_INDEX8,W32_DISPLAY_GRANT_NATIVE16,CIUKI_PRESENT_INDEX8,"convert"},
    };
    for (unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        unsigned sb=cvp_surface_bytes(cases[i].asked);
        struct ciuki_present_surface t={640,480,640*sb,640*480*sb,cases[i].asked};
        lease_extra=0x110; lease_first=cases[i].first;
        lease_mode(cases[i].mode,t,1);
        lease_extra=0; lease_first=0;
        assert(held.surface.format==cases[i].granted && held.surface.pitch==t.pitch && held.surface.size==t.size);
        assert(layout.format==cases[i].granted);
        fill_source(); reads=views=0;
        assert(!present(0,0)); reference(NULL); same(cases[i].path);
        assert(!reads && !strcmp(record.path,cases[i].path));
        unlease();
    }
    /* Any other GRANT first is refused before dispatch. */
    struct ciuki_w32_display_args bad={.action=W32_DISPLAY_GRANT,.first=2};
    assert(!ciuki_w32_display_record_valid(&bad));
    puts("PASS fx-hlplay native 16-bit lease: NATIVE16 grants XRGB1555 on the 5:5:5 mode and RGB565 on 5:6:5 (direct), "
         "no flag or another depth keeps the asked format, other first values refused");
}

/* fx-hlplay round 4: page flip. The leased program's frame goes into the
 * page the scanout does not show, then the display start moves there; the
 * shown page always equals every frame presented so far (cvp_surface_blit
 * reference, accumulated over the damage) and is never written while shown.
 * Default build: an accelerator that implements accel_ops.flip and
 * wait_vblank (the fx-deskaccel Savage glue's contract) and writes its
 * offscreen rows with write_rect. -DFLIP_VBE_FIXTURE: no accelerator, the
 * second page through fbdev's write-combined alias and the display start
 * through biosvm_video_display_start (VESAAdjustFrame, VBE 4F07h BL=80h). */
static uint8_t *flip_vram;              /* rows [480, 960) of the fixture's VRAM */
static uint32_t flip_row_shown, flip_calls, flip_writes, flip_writes_shown, vblank_waits;
static int flip_fail; /* the family refuses the next display start */
/* fx-hlplay round 5: a CRTC whose vertical retrace starts every
 * retrace_cycles TSC cycles (0: the wait returns at once, as on a BIOS whose
 * BL=80h does not wait or an emulated CRTC). */
static uint64_t retrace_cycles;
static __attribute__((unused)) unsigned panic_homes;
static void retrace_wait(void)
{
    if (!retrace_cycles) return;
    uint64_t next=(__builtin_ia32_rdtsc()/retrace_cycles+1)*retrace_cycles;
    while (__builtin_ia32_rdtsc()<next) __builtin_ia32_pause();
}
static uint8_t *page_at(uint32_t row)
{
    const struct fb_device *f=fbdev_get();
    return row ? flip_vram+(size_t)(row-f->height)*f->pitch : f->mapped;
}
static void same_page(uint32_t row, const char *what)
{
    const struct fb_device *f=fbdev_get();
    const uint8_t *page=page_at(row);
    for (unsigned y=0;y<f->height;y++)
        for (unsigned x=0;x<f->width*(f->bpp/8);x++)
            if ((page[(size_t)y*f->pitch+x]^expected[(size_t)y*f->pitch+x])&~reserved_bits(f,x)) {
                printf("FAIL %s: page %u row %u byte %u got %02x expected %02x\n",what,row,y,x,
                       page[(size_t)y*f->pitch+x],expected[(size_t)y*f->pitch+x]);
                exit(1);
            }
}
#ifndef FLIP_VBE_FIXTURE
static void *capture_reserve(uint32_t cap);
#endif
/* fx-hlplay round 5: a capture equals the page on screen, row by row. */
static void capture_is_page(uint32_t row, const char *what)
{
    const struct fb_device *f=fbdev_get();
    unsigned bytes=f->width*(f->bpp/8);
    uint8_t *got=malloc((size_t)f->width*f->height*4); assert(got);
#ifndef FLIP_VBE_FIXTURE
    reserve_hook=capture_reserve; /* the capture window is reserved once, here */
#endif
    assert(!fbdev_capture_rows(f->generation,0,f->height,got,f->width*f->height*4));
#ifndef FLIP_VBE_FIXTURE
    reserve_hook=0;
#endif
    const uint8_t *page=page_at(row), *other=page_at(row ? 0 : f->height);
    bool differs=false;
    for (unsigned y=0;y<f->height;y++) {
        if (memcmp(got+(size_t)y*bytes,page+(size_t)y*f->pitch,bytes)) {
            printf("FAIL %s: capture row %u is not page %u\n",what,y,row); exit(1);
        }
        if (memcmp(got+(size_t)y*bytes,other+(size_t)y*f->pitch,bytes)) differs=true;
    }
    assert(differs); /* the other page lacks the last frame: the capture read the shown one */
    free(got);
}
#ifdef FLIP_VBE_FIXTURE
static uint8_t *alias;
static uint32_t alias_cap;
static void *alias_reserve(uint32_t cap)
{
    if (!window || cap!=((2u*window_size+4096u+4095u)&~4095u)) return 0;
    if (!alias) { alias=calloc(1,cap); assert(alias); alias_cap=cap; }
    return alias;
}
static void *alias_replace(void *p, uint32_t cap, uint32_t phys, uint32_t bytes)
{
    if (!alias || p!=alias) return 0;
    const struct fb_device *f=fbdev_get();
    assert(cap==alias_cap && phys==f->phys && bytes==2u*f->pitch*f->height && bytes+(phys&4095)<=cap);
    flip_vram=alias+(phys&4095)+(size_t)f->pitch*f->height; /* the second page */
    return alias+(phys&4095);
}
int biosvm_video_display_start(uint32_t x, uint32_t y)
{
    /* Entered without the presenter (fbdev_flip_show) and only for row 0
     * or the second page. */
    assert(!presenter.owner && !x && (y==0 || y==fbdev_get()->height));
    if (flip_fail && y) { int e=flip_fail; flip_fail=0; return e; }
    retrace_wait(); /* BL=80h: the start is set during the next vertical retrace */
    flip_row_shown=y; flip_calls++;
    return 0;
}
#else
static int fake_sync(void *c) { (void)c; return 0; }
static bool fake_ready(void *c) { (void)c; return true; }
static unsigned fake_caps(void *c) { (void)c; return 1; }
static int fake_stop(void *c) { (void)c; return 0; }
static bool fake_small; /* offscreen rows short of a second page */
static uint32_t fake_offscreen(void *c, uint32_t *first)
{ (void)c; const struct fb_device *f=fbdev_get(); if (first) *first=f->height; return fake_small ? 2*f->height-1 : 2*f->height+32; }
static int fake_write(void *c, const struct fb_rect *dst, const struct fb_rect *clip, const void *rows, uint32_t stride)
{
    (void)c;
    const struct fb_device *f=fbdev_get();
    unsigned b=f->bpp/8;
    assert(clip->x==dst->x && clip->y==dst->y && dst->y>=(int32_t)f->height && dst->y+dst->height<=(int32_t)(2*f->height));
    if (flip_row_shown && dst->y>=(int32_t)flip_row_shown && dst->y<(int32_t)(flip_row_shown+f->height)) flip_writes_shown++;
    for (int32_t i=0;i<dst->height;i++)
        memcpy(flip_vram+(size_t)(dst->y-f->height+i)*f->pitch+(size_t)dst->x*b,(const uint8_t *)rows+(size_t)i*stride,
               (size_t)dst->width*b);
    flip_writes++;
    return 0;
}
static int fake_flip(void *c, uint32_t row, bool wait)
{
    (void)c; assert(!wait); assert(row==0 || row==fbdev_get()->height);
    if (flip_fail && row) { int e=flip_fail; flip_fail=0; return e; }
    flip_row_shown=row; flip_calls++; return 0;
}
static int fake_vblank(void *c) { (void)c; vblank_waits++; retrace_wait(); return 0; }
/* fx-hlplay round 5: register-only display start reset (panic path). */
static void fake_panic_home(void *c) { (void)c; flip_row_shown=0; panic_homes++; }
static const struct accel_ops fake_engine={.sync=fake_sync,.capabilities=fake_caps,.cpu_ready=fake_ready,
    .stop=fake_stop,.write_rect=fake_write,.offscreen=fake_offscreen,.wait_vblank=fake_vblank,.flip=fake_flip,
    .panic_home=fake_panic_home};
/* fx-glqual: an engine without a hardware cursor that a 3D claim holds. */
static unsigned claim_caps(void *c) { (void)c; return 0; }
/* fx-hlplay round 5: the uncached capture window over the engine's
 * offscreen rows (fbdev capture_page); the fixture's VRAM is flip_vram. */
static uint8_t capture_token[4096];
static unsigned capture_maps;
/* fx-legacydrm round 6: bytes of flip_vram (0: one page and 32 rows). */
static size_t flip_vram_bytes;
static void *capture_reserve(uint32_t cap)
{ return cap==change_capacity ? capture_token : 0; }
void *vmm_replace_mmio(void *p, uint32_t cap, uint32_t phys, uint32_t bytes)
{
    const struct fb_device *f=fbdev_get();
    uint32_t second=f->phys+f->pitch*f->height;
    size_t span=flip_vram_bytes ? flip_vram_bytes : (size_t)f->pitch*(f->height+32);
    assert(p==capture_token && cap==change_capacity && phys>=second && phys+bytes<=second+span);
    capture_maps++;
    return flip_vram+(phys-second);
}
#endif
/* Only the damaged source pixels change (the FRAME damage contract), so
 * the accumulated reference equals the whole surface after every frame. */
static void fill_damage(unsigned x, unsigned y, unsigned w, unsigned h)
{
    unsigned sb=cvp_surface_bytes(held.surface.format);
    for (unsigned j=y;j<y+h;j++)
        for (unsigned i=x*sb;i<(x+w)*sb;i++) user_frame[(size_t)j*held.surface.pitch+i]=(uint8_t)rnd();
}
static int present_damage(unsigned x, unsigned y, unsigned w, unsigned h)
{
    fill_damage(x,y,w,h);
    int e=present(pack(y,x),pack(h,w));
    reference(NULL);
    return e;
}
static void flip_frames(void)
{
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
#ifdef FLIP_VBE_FIXTURE
    reserve_hook=alias_reserve; replace_hook=alias_replace;
    const char *method="vbe";
#else
    const char *method="engine";
#endif
    lease_mode(0x111,s,1);
    const struct fb_device *f=fbdev_get();
#ifndef FLIP_VBE_FIXTURE
    flip_vram=calloc(1,(size_t)f->pitch*(f->height+32)); assert(flip_vram);
    acceleration=&fake_engine;
    capture_maps=0; panic_homes=0;
#endif
    flip_row_shown=flip_calls=flip_writes=flip_writes_shown=vblank_waits=0;
    /* Video memory short of a second page: the copy into the visible page. */
#ifdef FLIP_VBE_FIXTURE
    uint32_t vram=g_boot.display.vram_bytes;
    g_boot.display.vram_bytes=f->pitch*f->height*2-4096;
#else
    fake_small=true;
#endif
    fill_source(); assert(!present(0,0)); reference(NULL);
    assert(!strcmp(record.path,"direct") && !flip_calls && !lease_flip.row);
    same_page(0,"one page only");
#ifdef FLIP_VBE_FIXTURE
    g_boot.display.vram_bytes=vram;
#else
    fake_small=false;
#endif
    memset(f->mapped,0xa5,(size_t)f->pitch*f->height);
    whole_frame=true;
    /* 1: whole, into the second page, then shown. Row 0 keeps the stale
     * desktop bytes: it was never written while shown. */
    fill_source(); reads=0;
    assert(!present(0,0)); reference(NULL);
    assert(!reads && !strcmp(record.path,"flip") && flip_row_shown==480 && flip_calls==1);
    same_page(480,"first flipped frame");
    assert(f->mapped[0]==0xa5 && f->mapped[(size_t)f->pitch*479]==0xa5);
    /* 2: damaged, but row 0 has never been written: whole into row 0. */
    assert(!present_damage(101,37,333,203));
    assert(flip_row_shown==0 && flip_calls==2 && !strcmp(record.path,"flip"));
    same_page(0,"second page flip");
    /* 3-12: damage only; each page gets its own and the other page's last
     * change, never while shown. */
    static const unsigned rects[][4]={{10,10,50,40},{300,200,60,50},{0,0,640,1},{639,479,1,1},{100,400,200,80},
                                      {5,5,5,5},{320,0,320,480},{0,240,640,240},{77,77,1,300},{400,100,100,100}};
    for (unsigned i=0;i<10;i++) {
        assert(!present_damage(rects[i][0],rects[i][1],rects[i][2],rects[i][3]));
        assert(flip_calls==3+i && flip_row_shown==(i%2 ? 0u : 480u) && !strcmp(record.path,"flip-damage"));
        same_page(flip_row_shown,"flipped damage");
        /* fx-hlplay round 5: screen captures read the page on screen. */
        if (i>=8) capture_is_page(flip_row_shown,"capture of the shown page");
    }
#ifndef FLIP_VBE_FIXTURE
    assert(capture_maps==1); /* the engine page through the capture window, row 0 directly */
#endif
    assert(!flip_writes_shown && !reads);
#ifndef FLIP_VBE_FIXTURE
    assert(flip_writes);
#endif
    /* A frame faster than the retrace period waits for the last flip first:
     * the engine's own vertical-blank wait, or one refresh of sleep. */
    unsigned waits=vblank_waits, sleeps=present_sleeps;
    present_wait=true; g_ticks+=1;
    fill_damage(1,1,2,2);
    struct ciuki_w32_display_args q={.action=W32_DISPLAY_FRAME,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=USER_BASE,.first=pack(1,1),.count=pack(2,2)};
    w32_display_call(&game_thread,&q); assert(!q.error);
    reference(NULL);
    same_page(flip_row_shown,"paced flip");
#ifdef FLIP_VBE_FIXTURE
    assert(present_sleeps>sleeps); (void)waits;
#else
    assert(vblank_waits==waits+1); (void)sleeps;
#endif
    present_wait=false;
    /* GAMMA (set as the call does) makes the next frame whole on the hidden
     * page and the one after whole on the other. */
    for (unsigned k=0;k<256;k++) gamma.red[k]=(uint16_t)((255-k)*257);
    whole_frame=true;
    assert(!present_damage(10,10,5,5)); same_page(flip_row_shown,"gamma whole");
    assert(!present_damage(20,20,5,5)); same_page(flip_row_shown,"after gamma");
    for (unsigned k=0;k<256;k++) gamma.red[k]=gamma.green[k]=gamma.blue[k]=(uint16_t)(k*257);
    whole_frame=true;
    assert(!present_damage(0,0,1,1)); same_page(flip_row_shown,"identity gamma");
    /* The lease turns to the 3D path: row 0 again, written whole. */
    lease_render3d=true;
    assert(!present_damage(30,30,5,5));
    assert(flip_row_shown==0 && strncmp(record.path,"flip",4) && !strcmp(record.path,"direct"));
    same_page(0,"3d lease back at row 0");
    lease_render3d=false;
    /* The lease ends at row 0 whatever it showed. */
    assert(!present_damage(40,40,5,5) && flip_row_shown==480);
    /* fx-hlplay round 5: a panic now. Register families show row 0 at
     * once (panic_home); the VBE method copies the fatal screen (drawn into
     * row 0) into the second page, since it cannot call the BIOS. */
    fbdev_panic_scanout_home();
#ifdef FLIP_VBE_FIXTURE
    assert(flip_row_shown==480);
    memset(f->mapped,0x3c,(size_t)f->pitch*f->height); /* the fatal screen */
    fbdev_panic_mirror();
    for (unsigned y=0;y<f->height;y++)
        assert(!memcmp(page_at(480)+(size_t)y*f->pitch,f->mapped+(size_t)y*f->pitch,f->width*(f->bpp/8)));
#else
    assert(flip_row_shown==0 && panic_homes==1);
    fbdev_panic_mirror(); /* no CPU second page: nothing */
#endif
    unlease();
    assert(flip_row_shown==0 && !lease_flip.row);
    /* A display start the family refuses: that frame fails, the lease goes
     * back to row 0 for good and the next frame is written whole there. */
    lease_mode(0x111,s,1);
#ifndef FLIP_VBE_FIXTURE
    acceleration=&fake_engine;
#endif
    fill_source(); assert(!present(0,0)); reference(NULL);
    assert(flip_row_shown==480);
    assert(!present_damage(50,50,5,5) && flip_row_shown==0);
    flip_fail=-EIO;
    fill_damage(60,60,5,5);
    assert(present(pack(60,60),pack(5,5))!=0 && !flip_fail);
    reference(NULL);
    assert(flip_row_shown==0 && flip_refused);
    assert(!present_damage(70,70,5,5) && !strcmp(record.path,"direct"));
    same_page(0,"after a refused flip, whole at row 0");
    assert(!present_damage(80,80,5,5) && !strcmp(record.path,"direct-damage") && flip_row_shown==0);
    same_page(0,"no flip after a refusal");
#ifndef FLIP_VBE_FIXTURE
    /* fx-hlplay round 5: a CIUKI_ACCEL_FLIP page (the desktop's) is the
     * page a capture reads too (no lease flip is live after the refusal). */
    assert(!lease_flip.row && acceleration==&fake_engine);
    for (unsigned y=0;y<f->height;y++) memset(flip_vram+(size_t)y*f->pitch,(int)(y*7u+1u),f->width*(f->bpp/8));
    scanout_row=f->height; scanout_ops=acceleration; scanout_generation=f->generation;
    capture_is_page(f->height,"capture of a CIUKI_ACCEL_FLIP page");
    assert(capture_maps==2);
    scanout_row=0; scanout_ops=0;
#endif
    unlease();
    assert(!flip_refused || !display_present_active());
#ifndef FLIP_VBE_FIXTURE
    free(flip_vram); flip_vram=0;
#else
    reserve_hook=0; replace_hook=0;
#endif
    printf("PASS fx-hlplay page flip (%s): 13 frames into the hidden page, each shown page equals every frame so far, "
           "no write to the shown page, retrace wait before a fast frame, gamma whole on both pages, one-page video memory "
           "keeps the copy, a refused display start ends the flip, 3D lease and "
           "revoke back at row 0, captures read the shown page, a panic shows row 0 (engine) or mirrors it (vbe)\n",method);
}

#ifndef FLIP_VBE_FIXTURE
static unsigned flip_wc_mode, flip_wc_maps;
static uint8_t *flip_wc_view(void *ctx,uint32_t *first,uint32_t *end,uint32_t *pitch)
{
    (void)ctx; flip_wc_maps++;
    const struct fb_device *f=fbdev_get();
    *first=f->height; *end=2*f->height+32; *pitch=f->pitch+(flip_wc_mode==2 ? 4u : 0u);
    return flip_wc_mode==1 ? NULL : flip_vram;
}
static bool flip_wc_ready(void *ctx) { (void)ctx; return flip_wc_mode!=3; }
static int flip_wc_sync(void *ctx) { (void)ctx; return flip_wc_mode==3 ? -EIO : 0; }
static void flip_wc_frames(void)
{
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
    lease_mode(0x111,s,1);
    const struct fb_device *f=fbdev_get();
    flip_vram=calloc(1,(size_t)f->pitch*(f->height+32));assert(flip_vram);
    struct accel_ops engine=fake_engine;
    engine.offscreen_cpu=flip_wc_view;engine.cpu_ready=flip_wc_ready;engine.sync=flip_wc_sync;
    acceleration=&engine;
    flip_wc_mode=flip_wc_maps=flip_writes=flip_calls=flip_row_shown=0;
    uint64_t before=offscreen_cpu_bytes;
    fill_source();assert(!present(0,0));reference(NULL);
    assert(flip_wc_maps && !flip_writes && offscreen_cpu_bytes-before==640u*480u*2u);
    same_page(flip_row_shown,"WC hidden page");
    assert(!present_damage(2,3,7,9));same_page(flip_row_shown,"CPU visible page");
    before=offscreen_cpu_bytes;
    assert(!present_damage(10,11,5,6));same_page(flip_row_shown,"WC damage union");
    assert(offscreen_cpu_bytes>before && offscreen_cpu_bytes-before<640u*480u*2u && !flip_writes);
    /* No alias or an inconsistent alias refuses before any pixel, then
     * the family's existing host-data writer handles the exact rectangle. */
    for (unsigned mode=1;mode<=2;mode++) {
        uint32_t hidden=flip_row_shown ? 0 : f->height;
        if (!hidden) {assert(!present_damage(20,21,3,4));hidden=f->height;}
        flip_wc_mode=mode;
        unsigned writes=flip_writes;
        assert(!present_damage(22,23,3,4) && flip_writes>writes);
        same_page(flip_row_shown,"WC clean refusal, engine fallback");
    }
    if (!flip_row_shown) {flip_wc_mode=0;assert(!present_damage(25,26,3,4));}
    assert(flip_row_shown);assert(!present_damage(30,31,3,4));assert(!flip_row_shown);
    /* Failed idle proof: no engine replay, no flip, no writes. Retry still
     * reconstructs the page from the application's accumulated damage. */
    flip_wc_mode=3;unsigned writes=flip_writes,calls=flip_calls;
    before=offscreen_cpu_bytes;
    fill_damage(40,41,3,4);
    assert(present(pack(41,40),pack(4,3))==EIO);
    assert(flip_writes==writes && flip_calls==calls && offscreen_cpu_bytes==before);
    flip_wc_mode=0;
    assert(!present(pack(41,40),pack(4,3)));reference(NULL);same_page(flip_row_shown,"WC retry");
    unlease();free(flip_vram);flip_vram=0;acceleration=NULL;
    puts("PASS fx-hlaccel flip uploads: qualified WC, bounded damage, engine fallback only before writes, failed idle never replayed");
}
#endif

/* fx-hlplay round 5: the refresh period a flipped frame waits out is the
 * mode's own: the programmed CRTC timing, else two measured vertical
 * retraces (the engine's wait_vblank; two VBE 4F07h BL=80h calls), else the
 * EDID range limit's slowest vertical rate, else 50 Hz. A frame 1 ms after
 * the last flip then waits exactly that period (VBE: 1 ms sleeps; engine:
 * one retrace wait). */
static void flip_timing(void)
{
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
#ifdef FLIP_VBE_FIXTURE
    reserve_hook=alias_reserve; replace_hook=alias_replace;
#endif
    static const struct { uint32_t millihz, retrace_us; bool edid; const char *source; uint32_t lo, hi; } cases[]={
        {75000,0,false,"crtc",13334,13334},
        {0,16667,false,"retrace",16000,17400},
        {0,0,true,"edid-range",17858,17858},
        {0,0,false,"assumed",20000,20000}};
    uint64_t tsc=g_tsc_per_ms; uint32_t flags=g_boot.flags; uint8_t edid[128]; memcpy(edid,g_boot.edid,128);
    for (unsigned i=0;i<4;i++) {
        lease_mode(0x111,s,1);
        const struct fb_device *f=fbdev_get();
#ifndef FLIP_VBE_FIXTURE
        flip_vram=calloc(1,(size_t)f->pitch*(f->height+32)); assert(flip_vram);
        acceleration=&fake_engine;
#endif
        current_refresh=cases[i].millihz;                      /* display.c: the programmed timing */
        g_tsc_per_ms=100000; retrace_cycles=(uint64_t)cases[i].retrace_us*100u;
        memset(g_boot.edid,0,128); g_boot.flags&=~CBI_F_EDID_VALID;
        if (cases[i].edid) {
            memset(g_boot.edid+1,0xff,6); g_boot.edid[18]=1; g_boot.edid[19]=3;
            uint8_t *d=g_boot.edid+54+18; /* range limits in the second descriptor */
            d[3]=0xfd; d[5]=56; d[6]=75; d[7]=30; d[8]=60; d[9]=8;
            g_boot.flags|=CBI_F_EDID_VALID;
        }
        flip_row_shown=flip_calls=vblank_waits=0;
        fill_source(); assert(!present(0,0)); reference(NULL);
        assert(!strcmp(record.path,"flip") && flip_row_shown==480);
        const char *source=0;
        uint32_t us=fbdev_flip_timing(f->generation,&source);
        if (!source || strcmp(source,cases[i].source) || us<cases[i].lo || us>cases[i].hi) {
            printf("FAIL flip timing case %u: %s %u us\n",i,source ? source : "none",us); exit(1);
        }
        uint32_t period_ms=(us+999u)/1000u+1u;
        unsigned waits=vblank_waits, sleeps=present_sleeps;
        present_wait=true; g_ticks+=1; next_frame=0; /* no 60 Hz pacing sleep: only the flip's own wait */
        fill_damage(3,3,2,2);
        struct ciuki_w32_display_args q={.action=W32_DISPLAY_FRAME,.pid=other.pid,.token=held.token,
            .generation=held.generation,.address=USER_BASE,.first=pack(3,3),.count=pack(2,2)};
        w32_display_call(&game_thread,&q); assert(!q.error);
        reference(NULL); same_page(flip_row_shown,"paced flip with the mode's refresh");
#ifdef FLIP_VBE_FIXTURE
        assert(present_sleeps-sleeps==period_ms-1u); (void)waits;
#else
        assert(vblank_waits==waits+1u && present_sleeps==sleeps); (void)period_ms;
#endif
        present_wait=false;
        unlease();
#ifndef FLIP_VBE_FIXTURE
        free(flip_vram); flip_vram=0;
#endif
#ifdef FLIP_VBE_FIXTURE
        printf("PASS fx-hlplay flip refresh (vbe): source=%s period_us=%u, a frame 1 ms after the flip sleeps %u ms\n",
               source,us,period_ms-1u);
#else
        printf("PASS fx-hlplay flip refresh (engine): source=%s period_us=%u, a frame 1 ms after the flip waits one "
               "retrace (wait_vblank), no sleep\n",source,us);
#endif
    }
    g_tsc_per_ms=tsc; retrace_cycles=0; g_boot.flags=flags; memcpy(g_boot.edid,edid,128); current_refresh=0;
#ifdef FLIP_VBE_FIXTURE
    reserve_hook=0; replace_hook=0;
#endif
}

#ifndef FLIP_VBE_FIXTURE
/* fx-deskaccel round 6: CIUKI_ACCEL_REFRESH (fbdev.c refresh_query). The
 * period without a wait after the first query of a generation: the CRTC
 * rate set with the mode, else two retrace starts of the engine's wait
 * (timed once); the CRTC lines from accel_ops.crtc_lines when they describe
 * the mode; -EOPNOTSUPP with nothing known, -EINVAL for another selector. */
static uint32_t lines_total, lines_sync, lines_display;
static unsigned lines_calls;
static int fake_lines(void *c, uint32_t *total, uint32_t *sync, uint32_t *shown)
{ (void)c; lines_calls++; *total=lines_total; *sync=lines_sync; *shown=lines_display; return 0; }
static const struct accel_ops fake_engine_lines={.sync=fake_sync,.capabilities=fake_caps,.cpu_ready=fake_ready,
    .stop=fake_stop,.write_rect=fake_write,.offscreen=fake_offscreen,.wait_vblank=fake_vblank,.flip=fake_flip,
    .panic_home=fake_panic_home,.crtc_lines=fake_lines};
static int refresh_request(uint32_t colour)
{
    struct ciuki_accel_request q={.size=sizeof(q),.operation=CIUKI_ACCEL_REFRESH,.generation=fbdev_get()->generation,
        .colour=colour};
    return fbdev_accel_request(&q);
}
static void refresh_query_test(void)
{
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
    uint64_t tsc=g_tsc_per_ms;
    lease_mode(0x111,s,1);
    flip_vram=calloc(1,(size_t)fbdev_get()->pitch*(fbdev_get()->height+32)); assert(flip_vram);
    g_tsc_per_ms=100000; retrace_cycles=16667u*100u; current_refresh=0;
    /* Retrace measured once, the lines of a 640x480 CRTC used. */
    acceleration=&fake_engine_lines; refresh.known=false;
    lines_total=525; lines_sync=490; lines_display=fbdev_get()->height; lines_calls=0;
    unsigned waits=vblank_waits;
    int us=refresh_request(CIUKI_REFRESH_PERIOD);
    assert(us>=16000 && us<=17400 && vblank_waits==waits+2u && lines_calls==1);
    assert(refresh_request(CIUKI_REFRESH_LINES)==(int)(525u<<16|490u));
    assert(refresh_request(CIUKI_REFRESH_PERIOD)==us && vblank_waits==waits+2u && lines_calls==1);   /* no second wait */
    assert(refresh_request(7)==-EINVAL);
    /* Lines that do not describe the mode are not passed on. */
    refresh.known=false; lines_display=fbdev_get()->height+1;
    assert(refresh_request(CIUKI_REFRESH_PERIOD)>=16000 && refresh_request(CIUKI_REFRESH_LINES)==0);
    refresh.known=false; lines_display=fbdev_get()->height; lines_sync=lines_total;
    assert(refresh_request(CIUKI_REFRESH_LINES)==0);
    /* The CRTC rate set with the mode: no wait at all. */
    refresh.known=false; current_refresh=75000; waits=vblank_waits;
    assert(refresh_request(CIUKI_REFRESH_PERIOD)==13334 && vblank_waits==waits);
    /* A driver without a retrace wait or lines, no programmed rate: nothing known. */
    refresh.known=false; current_refresh=0; acceleration=0;
    assert(refresh_request(CIUKI_REFRESH_PERIOD)==-EOPNOTSUPP && refresh_request(CIUKI_REFRESH_LINES)==-EOPNOTSUPP);
    acceleration=&fake_engine;
    g_tsc_per_ms=tsc; retrace_cycles=0; refresh.known=false;
    unlease(); free(flip_vram); flip_vram=0;
    puts("PASS fx-deskaccel refresh query: period from the CRTC rate or two timed retraces (once per generation), CRTC lines when they describe the mode");
}
/* fx-deskmotion2: EXA markers (abi.h CIUKI_ACCEL_COPY_MARK/WAIT_MARKER,
 * fbdev.c copy_marked/marker_settle). The engine keeps a queued copy until
 * sync() (WaitMarker) proves it done; cpu_ready() is false meanwhile. */
static unsigned mark_queued, mark_syncs, mark_copies, plain_copies;
static int mark_fail;
static int mark_sync(void *c) { (void)c; if (mark_queued) mark_syncs++; mark_queued=0; return mark_fail==2 ? -EIO : 0; }
static bool mark_ready(void *c) { (void)c; return !mark_queued; }
static int mark_copy(void *c, const struct fb_rect *r, int32_t x, int32_t y)
{ (void)c; (void)r; (void)x; (void)y; if (mark_fail==1) return -EIO; mark_queued++; mark_copies++; return 0; }
static int plain_copy(void *c, const struct fb_rect *r, int32_t x, int32_t y)
{ (void)c; (void)r; (void)x; (void)y; plain_copies++; return 0; }
static const struct accel_ops fake_engine_marks={.sync=mark_sync,.copy_rect=plain_copy,.capabilities=fake_caps,.cpu_ready=mark_ready,
    .stop=fake_stop,.write_rect=fake_write,.offscreen=fake_offscreen,.wait_vblank=fake_vblank,.flip=fake_flip,
    .panic_home=fake_panic_home,.copy_mark=mark_copy};
static const struct accel_ops fake_engine_nomarks={.sync=mark_sync,.copy_rect=plain_copy,.capabilities=fake_caps,.cpu_ready=mark_ready,
    .stop=fake_stop,.write_rect=fake_write,.offscreen=fake_offscreen,.wait_vblank=fake_vblank,.flip=fake_flip,
    .panic_home=fake_panic_home};
static int accel_op(uint32_t operation, uint32_t colour)
{
    struct ciuki_accel_request q={.size=sizeof(q),.operation=operation,.generation=fbdev_get()->generation,.colour=colour,
        .rect={0,0,16,8,64,32}};
    return fbdev_accel_request(&q);
}
static void marker_test(void)
{
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
    lease_mode(0x111,s,1);
    flip_vram=calloc(1,(size_t)fbdev_get()->pitch*(fbdev_get()->height+32)); assert(flip_vram);
    const struct accel_ops *saved=acceleration;
    /* Advertised in QUERY only by a driver that queues marked copies. */
    acceleration=&fake_engine_nomarks;
    assert(!(accel_op(CIUKI_ACCEL_QUERY,0)&(int)CIUKI_ACCEL_CAP_MARKERS));
    /* Without copy_mark the marked request is the synchronous copy: 0, no marker. */
    assert(accel_op(CIUKI_ACCEL_COPY_MARK,0)==0 && plain_copies==1 && !mark_queued);
    acceleration=&fake_engine_marks;
    assert(accel_op(CIUKI_ACCEL_QUERY,0)&(int)CIUKI_ACCEL_CAP_MARKERS);
    /* Queued: markers 1 and 2, the engine not idle, no wait taken. */
    int m1=accel_op(CIUKI_ACCEL_COPY_MARK,0), m2=accel_op(CIUKI_ACCEL_COPY_MARK,0);
    assert(m1>0 && m2==m1+1 && mark_copies==2 && mark_queued==2 && !mark_syncs && !fbdev_cpu_ready());
    /* A marker never returned, and 0, are refused. */
    assert(accel_op(CIUKI_ACCEL_WAIT_MARKER,(uint32_t)m2+1)==-EINVAL && accel_op(CIUKI_ACCEL_WAIT_MARKER,0)==-EINVAL);
    /* WaitMarker: one sync proves both; the later marker is then passed at once. */
    assert(accel_op(CIUKI_ACCEL_WAIT_MARKER,(uint32_t)m1)>=0 && mark_syncs==1 && !mark_queued && fbdev_cpu_ready());
    assert(accel_op(CIUKI_ACCEL_WAIT_MARKER,(uint32_t)m2)==0 && mark_syncs==1);
    /* exaWaitSync before CPU access: a CPU present after a queued copy waits first. */
    assert(accel_op(CIUKI_ACCEL_COPY_MARK,0)>0 && mark_queued==1);
    struct fb_surface src={.pixels=calloc(1,64*32*4),.width=64,.height=32,.pitch=256,.size=64*32*4};
    assert(src.pixels);
    struct fb_rect r={0,0,64,32};
    assert(!fbdev_present_to(fbdev_get(),&src,&r) && !mark_queued && mark_syncs==2);
    free((void *)src.pixels);
    /* A failed queue is the copy's failure (-EAGAIN: rebuild from RAM); a
     * failed wait is -EIO (the driver quarantined the engine). */
    mark_fail=1; assert(accel_op(CIUKI_ACCEL_COPY_MARK,0)==-EAGAIN); mark_fail=0;
    int m3=accel_op(CIUKI_ACCEL_COPY_MARK,0); assert(m3>0);
    mark_fail=2; assert(accel_op(CIUKI_ACCEL_WAIT_MARKER,(uint32_t)m3)==-EIO); mark_fail=0;
    /* Other colour values of COPY stay ignored (gfxdemo sends its fill colour). */
    unsigned plain=plain_copies;
    assert(accel_op(CIUKI_ACCEL_COPY,0x527e99)==0 && plain_copies==plain+1 && !mark_queued);
    acceleration=saved;
    unlease(); free(flip_vram); flip_vram=0;
    puts("PASS fx-deskmotion2 markers: COPY_MARK queues and returns a marker, WAIT_MARKER syncs once, CPU access waits first, QUERY advertises it");
}
#endif
/* First frame and the frame after a PALETTE change are whole even with damage. */
static void forced_full(void)
{
    struct ciuki_present_surface s={320,200,320,64000,CIUKI_PRESENT_INDEX8};
    lease_mode(0x111,s,2); fill_source();
    assert(!present(pack(10,10),pack(5,5))); reference(NULL); same("first frame with damage is whole");
    fill_source();
    for (unsigned i=0;i<256;i++) { uint32_t c=rnd(); memcpy(user+i*4,&c,4); }
    struct ciuki_w32_display_args q={.action=W32_DISPLAY_PALETTE,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=0,.first=0,.count=256};
    w32_display_call(&game_thread,&q); assert(!q.error);
    assert(!present(pack(10,10),pack(5,5))); reference(NULL); same("palette change makes the next frame whole");
    fill_source();
    assert(!present(pack(10,10),pack(5,5))); cvp_rect r=damage_rect(10,10,5,5); reference(&r); same("then damage again");
    unlease();
    puts("PASS fx-swpresent whole frame forced on the first frame and after a palette change");
}

struct cost { unsigned lease, presenter, reads, read_bytes, drains, preempts; double ns, cycles; };
static struct cost measure_damage(unsigned frames, uint32_t first, uint32_t count)
{
    struct cost c={0};
    lease_locks=presenter_locks=reads=read_bytes=preempts=0; unsigned drains=drain_calls;
    lock_observer=observe;
    struct timespec a,b; timespec_get(&a,TIME_UTC);
    uint64_t t0=__builtin_ia32_rdtsc();
    for (unsigned i=0;i<frames;i++) assert(!present(first,count));
    uint64_t t1=__builtin_ia32_rdtsc();
    timespec_get(&b,TIME_UTC);
    lock_observer=0;
    c.lease=lease_locks/frames; c.presenter=presenter_locks/frames; c.reads=reads/frames;
    c.read_bytes=read_bytes/frames; c.drains=(drain_calls-drains)/frames; c.preempts=preempts/frames;
    c.ns=((b.tv_sec-a.tv_sec)*1e9+(b.tv_nsec-a.tv_nsec))/frames; c.cycles=(double)(t1-t0)/frames;
    return c;
}
static struct cost measure(unsigned frames) { return measure_damage(frames,0,0); }
/* fx-scperf: StarCraft's 640x480x8 INDEX8 primary on the 8-bpp mode (trial
 * upd12q on the T23: path=convert, 8.5 ms average and 52 ms peak per frame,
 * lut_pixel and swdib_write about 30 % of the CPU at 60 frames a second).
 * The program's indices are the scanout's (lease_indexed), so the frame is
 * written straight from the pinned pages ("direct", no conversion pass), in
 * whole dwords, and a damaged frame writes only its rectangle. Prints the
 * host cost of the whole frame, the 640x352 map view and a 64x64 sprite. */
static void indexed_costs(bool bench)
{
    lease_extra=0x105;
    lease_mode(0x105,(struct ciuki_present_surface){640,480,640,640*480,CIUKI_PRESENT_INDEX8},1);
    const struct fb_device *f=fbdev_get();
    static const struct { const char *name; unsigned x, y, w, h; } areas[]={
        {"whole",0,0,640,480},{"map view 640x352",0,0,640,352},{"sprite 64x64",301,203,64,64}};
    for (unsigned i=0;i<3;i++) {
        fill_source();
        uint32_t first=i ? pack(areas[i].y,areas[i].x) : 0, count=i ? pack(areas[i].h,areas[i].w) : 0;
        assert(!present(first,count));
        for (unsigned y=0;y<480;y++)
            if (y>=areas[i].y && y<areas[i].y+areas[i].h)
                assert(!memcmp(f->mapped+(size_t)y*f->pitch+areas[i].x,user_frame+(size_t)y*640+areas[i].x,areas[i].w));
        if (!bench) assert(!strcmp(record.path,i ? "direct-damage" : "direct") && !reads);
        views=view_bytes=0;
        struct cost c=measure_damage(bench ? 200 : 3,first,count);
        printf("cost 640x480 INDEX8 -> 640x480x8 %s (%s): lease_locks=%u presenter_locks=%u ua_read=%u "
               "lfb_bytes=%u drains=%u preempt_points=%u host_ns=%.0f host_cycles=%.0f\n",
               areas[i].name,record.path,c.lease,c.presenter,c.reads,areas[i].w*areas[i].h,c.drains,c.preempts,c.ns,c.cycles);
    }
    unlease(); lease_extra=0;
    if (!bench) puts("PASS fx-scperf 640x480x8 INDEX8 lease: direct from the pinned pages (no conversion), "
                     "whole and damaged frames equal the program's indices");
}
static void costs(bool bench)
{
    static const struct { uint16_t mode; const char *name; unsigned format; bool gamma; } targets[]={
        {0x112,"640x480x32",CIUKI_PRESENT_XRGB8888,false},{0x111,"640x480x16",CIUKI_PRESENT_XRGB8888,false},
        {0x111,"640x480x16",CIUKI_PRESENT_RGB565,false},
        /* fx-hlplay round 3: a gamma ramp and the RGB555 mode convert. */
        {0x111,"640x480x16 gamma",CIUKI_PRESENT_RGB565,true},{0x110,"640x480x15",CIUKI_PRESENT_RGB565,false}};
    for (unsigned i=0;i<5;i++) {
        unsigned sb=cvp_surface_bytes(targets[i].format);
        struct ciuki_present_surface s={640,480,640*sb,640*480*sb,targets[i].format};
        lease_extra=0x110; lease_mode(targets[i].mode,s,1); lease_extra=0; fill_source();
        if (targets[i].gamma) for (unsigned k=0;k<256;k++) gamma.red[k]=gamma.green[k]=gamma.blue[k]=(uint16_t)((255-k)*257);
        assert(!present(0,0)); reference(NULL); same("bench frame");
        views=view_bytes=0;
        struct cost c=measure(bench ? 50 : 3);
        const struct fb_device *f=fbdev_get();
        unsigned scanout=f->width*f->height*(f->bpp/8);
        printf("cost 640x480 %s -> %s (%s): lease_locks=%u presenter_locks=%u ua_read=%u read_bytes=%u "
               "lfb_bytes=%u drains=%u preempt_points=%u host_ns=%.0f host_cycles=%.0f\n",
               sb==4 ? "XRGB8888" : "RGB565",targets[i].name,record.path,c.lease,c.presenter,c.reads,c.read_bytes,
               scanout,c.drains,c.preempts,c.ns,c.cycles);
        /* fx-swpresent bound: one user read per contiguous run and one lease
         * and one presenter hold per band, never per 256-pixel tile. */
        if (!bench) {
            assert(c.presenter<=64 && c.lease<=72 && c.drains<=64);
            assert(!c.reads && !c.read_bytes);
            assert(!strcmp(record.path,(targets[i].mode==0x111 && sb==4) || targets[i].gamma ||
                           targets[i].mode==0x110 ? "convert" : "direct"));
        }
        unlease();
        for (unsigned k=0;k<256;k++) gamma.red[k]=gamma.green[k]=gamma.blue[k]=(uint16_t)(k*257);
    }
    if (!bench) puts("PASS fx-swpresent per-frame bounds: <=64 user reads, presenter and lease holds per 640x480 frame");
}
/* fx-ddraw8: Worms Armageddon's 640x480x8 DirectDraw primary (T23 upd12f).
 * On the 8-bpp mode the frame copies the program's indices unchanged and
 * every PALETTE call loads those entries (gamma applied) into the DAC
 * through the video BIOS; no RGB332 quantisation, and a palette change
 * alone is no full repaint. */
static unsigned dac_calls, dac_first, dac_count;
static uint8_t dac_table[256*4];
static int dac_error;
/* fx-ddraw8b: SetEntries calls of other threads that arrive while this DAC
 * load runs (the VBE call sleeps in the BIOS VM; the lease lock is free). */
static bool dac_nested;
static struct proc_thread second_thread={.process=&other};
static void nested_palette(unsigned first, unsigned count, uint32_t value)
{
    for (unsigned i=0;i<count;i++) memcpy(user+i*4,&value,4);
    struct ciuki_w32_display_args q={.action=W32_DISPLAY_PALETTE,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=0,.first=first,.count=count};
    unsigned before=dac_calls;
    w32_display_call(&second_thread,&q);
    assert(!q.error && dac_calls==before); /* widened the dirty range, no load of its own */
}
/* fx-gamesquit round 3: the DAC precision the VESA driver reports (VBE
 * route; this harness links no display.c). */
static unsigned dac_bits_now=8;
unsigned biosvm_video_dac_bits(void) { return dac_bits_now; }
int biosvm_video_palette(unsigned first, unsigned count, const uint8_t *bgr0)
{
    assert(first<256 && count && count<=256-first && bgr0);
    dac_calls++; dac_first=first; dac_count=count;
    memcpy(dac_table+first*4,bgr0,count*4);
    if (dac_nested) {
        dac_nested=false;
        nested_palette(16,1,0x0a0b0c); /* the same entry again: the later value must win */
        nested_palette(200,2,0x112233);
    }
    return dac_error;
}
static void indexed_lease(void)
{
    lease_extra=0x105;
    lease_mode(0x105,(struct ciuki_present_surface){640,480,640,640*480,CIUKI_PRESENT_INDEX8},1);
    const struct fb_device *f=fbdev_get();
    assert(f->bpp==8 && f->pitch==640 && held.scale==1);
    uint32_t entries[256];
    for (unsigned i=0;i<256;i++) { entries[i]=rnd()&0xffffff; memcpy(user+i*4,&entries[i],4); }
    struct ciuki_w32_display_args q={.action=W32_DISPLAY_PALETTE,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=0,.first=0,.count=256};
    w32_display_call(&game_thread,&q); assert(!q.error && dac_calls==1 && dac_first==0 && dac_count==256);
    assert(q.result==W32_DISPLAY_PALETTE_SHOWN); /* fx-wormsmatch round 2: the DAC shows it, no frame needed */
    palette_answers[1]++;
    for (unsigned i=0;i<256;i++)
        assert(dac_table[i*4]==(entries[i]&255) && dac_table[i*4+1]==((entries[i]>>8)&255) &&
               dac_table[i*4+2]==((entries[i]>>16)&255) && !dac_table[i*4+3]);
    fill_source();
    assert(!present(0,0));
    for (unsigned y=0;y<480;y++) assert(!memcmp(f->mapped+(size_t)y*f->pitch,user_frame+(size_t)y*640,640));
    assert(!strcmp(record.path,"direct")); /* fx-scperf: no conversion pass */
    /* A fade step: two entries, one DAC load of those two, no repaint. */
    entries[16]=0x102030; entries[17]=0x405060;
    memcpy(user,&entries[16],8);
    q=(struct ciuki_w32_display_args){.action=W32_DISPLAY_PALETTE,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=0,.first=16,.count=2};
    w32_display_call(&game_thread,&q); assert(!q.error && dac_calls==2 && dac_first==16 && dac_count==2);
    assert(q.result==W32_DISPLAY_PALETTE_SHOWN);
    assert(dac_table[16*4]==0x30 && dac_table[16*4+2]==0x10 && dac_table[17*4+1]==0x50 && !whole_frame);
    /* A refused DAC load does not fail SetEntries (the table is kept). */
    dac_error=-EBUSY; memcpy(user,&entries[16],4);
    q.first=16; q.count=1; w32_display_call(&game_thread,&q); assert(!q.error && dac_calls==3);
    dac_error=0;
    fill_source();
    assert(!present(pack(10,20),pack(30,40)));
    for (unsigned y=0;y<480;y++)
        for (unsigned x=0;x<640;x++)
            if (y>=10 && y<40 && x>=20 && x<60) assert(f->mapped[(size_t)y*640+x]==user_frame[(size_t)y*640+x]);
    assert(!strcmp(record.path,"direct-damage")); /* fx-scperf */
    /* fx-ddraw8b: two SetEntries of other threads arrive during this load.
     * They load nothing themselves; the running loader takes the union of
     * their entries on its next pass, from the current table, so the DAC
     * ends with the latest colours in update order. */
    entries[16]=0x405060; memcpy(user,&entries[16],4);
    q=(struct ciuki_w32_display_args){.action=W32_DISPLAY_PALETTE,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=0,.first=16,.count=1};
    unsigned before=dac_calls; dac_nested=true;
    w32_display_call(&game_thread,&q);
    assert(!q.error && dac_calls==before+2 && dac_first==16 && dac_count==186);
    assert(dac_table[16*4]==0x0c && dac_table[16*4+1]==0x0b && dac_table[16*4+2]==0x0a);
    assert(dac_table[201*4]==0x33 && dac_table[201*4+2]==0x11 && !game_thread.cleanup && !second_thread.cleanup);
    assert(dac_loads>=5 && !dac_loading && dac_dirty_first==256 && !dac_dirty_end);
    /* Host cost of one kernel palette call per fade step (copy, table, DAC
     * entries; the DAC load itself is the fixture's). */
    struct timespec t0,t1; unsigned steps=256;
    for (unsigned n=1;n<=256;n+=255) {
        q.first=0; q.count=n; before=dac_calls;
        timespec_get(&t0,TIME_UTC);
        for (unsigned i=0;i<steps;i++) w32_display_call(&game_thread,&q);
        timespec_get(&t1,TIME_UTC);
        assert(dac_calls==before+steps);
        printf("COST fx-ddraw8b kernel palette call count=%u: host_ns=%.0f dac_loads_per_call=1 vbe_4f09_per_call=1\n",n,
               ((t1.tv_sec-t0.tv_sec)*1e9+(t1.tv_nsec-t0.tv_nsec))/steps);
    }
    unlease(); lease_extra=0;
    puts("PASS fx-ddraw8 640x480x8 INDEX8 lease on the 8-bpp mode: indices copied unchanged (full and damaged frames), "
         "SetEntries -> one DAC load of the changed entries, no repaint for a palette change, refused load kept the table");
    puts("PASS fx-ddraw8b concurrent SetEntries during a DAC load: no own load, merged into the running loader's next pass, latest colours in update order");
    assert(palette_answers[0] && palette_answers[1]);
    printf("PASS fx-wormsmatch PALETTE answer: W32_DISPLAY_PALETTE_SHOWN on the indexed scanout (%u calls), 1 on converting scanouts "
           "(%u calls, the next whole frame shows it)\n", palette_answers[1], palette_answers[0]);
}

/* fx-gamesquit item 5 (trial upd12n, games.worms-intro.bmp): both screen
 * read-backs of an INDEX8 lease on the 8-bpp mode, the SSH snapshot
 * (display_capture_system, banded) and the desktop's W32_DISPLAY_CAPTURE,
 * give the colours on the DAC for the scanout's indices: the mode's system
 * palette before the program's first SetEntries, then the loaded entries
 * (after gamma), not the program's table while a load is refused. Before the
 * fix both expanded the indices through the RGB332 encoding. */
#define SNAP_RECORD 4096u
static int ssh_snapshot(void)
{
    const struct fb_device *f=fbdev_get();
    struct ciuki_display_capture q={.version=CIUKI_DISPLAY_CAPTURE_VERSION,.size=sizeof(q),
        .address=CAPTURE_USER,.capacity=f->width*f->height*4};
    memcpy(user+SNAP_RECORD,&q,sizeof(q));
    int e=display_capture_system(&desktop,SNAP_RECORD);
    assert(!pins_live && !contig_block && !capture_thread.cleanup);
    return e;
}
static int desktop_capture(void)
{
    const struct fb_device *f=fbdev_get();
    struct ciuki_w32_display_args q={.action=W32_DISPLAY_CAPTURE,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=CAPTURE_USER,.count=f->width*f->height*4};
    w32_display_call(&desk_thread,&q);
    assert(!pins_live && !contig_block && !desk_thread.cleanup);
    return (int)q.error;
}
static uint32_t system_colour(const struct fb_device *f, unsigned i)
{
    unsigned r=(i>>f->red_pos)&7u, g=(i>>f->green_pos)&7u, b=(i>>f->blue_pos)&3u;
    return (r*255/7)<<16 | (g*255/7)<<8 | b*255/3;
}
static void captures_are(const uint32_t colour[256], const char *what)
{
    const struct fb_device *f=fbdev_get();
    for (unsigned path=0;path<2;path++) {
        memset(capture_user,0xee,capture_user_bytes);
        int e=path ? desktop_capture() : ssh_snapshot();
        if (e) { printf("FAIL %s: %s capture error %d\n",what,path ? "desktop" : "ssh",e); exit(1); }
        for (unsigned y=0;y<f->height;y++)
            for (unsigned x=0;x<f->width;x++) {
                uint32_t got, want=colour[f->mapped[(size_t)y*f->pitch+x]];
                memcpy(&got,capture_user+((size_t)y*f->width+x)*4,4);
                if (got!=want) {
                    printf("FAIL %s: %s capture pixel %u,%u index %u: %06x expected %06x\n",what,path ? "desktop" : "ssh",
                           x,y,f->mapped[(size_t)y*f->pitch+x],got,want);
                    exit(1);
                }
            }
    }
}
static void indexed_capture(void)
{
    lease_extra=0x105;
    lease_mode(0x105,(struct ciuki_present_surface){640,480,640,640*480,CIUKI_PRESENT_INDEX8},1);
    const struct fb_device *f=fbdev_get();
    assert(f->bpp==8 && f->red_size==3 && f->green_size==3 && f->blue_size==2);
    capture_user_bytes=f->width*f->height*4; capture_user=malloc(capture_user_bytes); assert(capture_user);
    uint32_t shown[256];
    for (unsigned i=0;i<256;i++) shown[i]=system_colour(f,i);
    fill_source();
    assert(!present(0,0));
    captures_are(shown,"no SetEntries yet: the mode's system palette");
    /* The program's palette (Worms: a logo ramp), one load of 256 entries. */
    uint32_t entries[256];
    for (unsigned i=0;i<256;i++) { entries[i]=rnd()&0xffffff; memcpy(user+i*4,&entries[i],4); shown[i]=entries[i]; }
    struct ciuki_w32_display_args q={.action=W32_DISPLAY_PALETTE,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=0,.first=0,.count=256};
    w32_display_call(&game_thread,&q); assert(!q.error);
    captures_are(shown,"after SetEntries(0,256)");
    /* The table takes one page past the pixels: the SSH band (25 rows),
     * the desktop's whole screen. */
    assert(!ssh_snapshot() && contig_last==(65536u/(640*4)*640*4+4095)/4096+1);
    assert(!desktop_capture() && contig_last==640*480*4/4096+1);
    /* A refused DAC load leaves the old colour on the screen and in the shot. */
    uint32_t refused=0x0badf0; memcpy(user,&refused,4);
    dac_error=-EBUSY;
    q.first=5; q.count=1; w32_display_call(&game_thread,&q); assert(!q.error && palette[5]==refused);
    dac_error=0;
    captures_are(shown,"refused DAC load");
    /* A fade step that loads: the shot follows it; the gamma ramp applies. */
    q.first=5; q.count=1; w32_display_call(&game_thread,&q); assert(!q.error);
    shown[5]=refused;
    captures_are(shown,"fade step loaded");
    struct ciuki_present_gamma ramp;
    for (unsigned i=0;i<256;i++) ramp.red[i]=ramp.green[i]=ramp.blue[i]=(uint16_t)((255-i)*257);
    memcpy(user,&ramp,sizeof(ramp));
    q=(struct ciuki_w32_display_args){.action=W32_DISPLAY_GAMMA,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=0};
    assert(sizeof(ramp)<=sizeof(user));
    w32_display_call(&game_thread,&q); assert(!q.error);
    for (unsigned i=0;i<256;i++) shown[i]=~shown[i]&0xffffffu;
    captures_are(shown,"inverting gamma ramp");
    /* fx-gamesquit round 3 (lead decision 3): a six-bit DAC (a VBE mode set
     * restores six bits; the Savage lease accepts the six bits an S3 BIOS
     * mode leaves). The load scales each byte to six bits with rounding
     * (load_indexed, vesa_ddx_palette) and the DAC shows 64 levels: the shot
     * reports each as its 8-bit level by bit replication, never the byte the
     * program sent. */
    for (unsigned i=0;i<256;i++) ramp.red[i]=ramp.green[i]=ramp.blue[i]=(uint16_t)(i*257);
    memcpy(user,&ramp,sizeof(ramp)); dac_bits_now=6;
    w32_display_call(&game_thread,&q); assert(!q.error);
    static const struct { uint8_t sent, shown; } six[]={{0,0},{1,0},{2,0},{3,4},{127,125},{128,130},{252,251},{253,255},{255,255}};
    for (unsigned k=0;k<sizeof(six)/sizeof(six[0]);k++) {
        unsigned c=six[k].sent, d=(c*63+127)/255;
        assert(((d<<2)|(d>>4))==six[k].shown);   /* the table itself: VGA 6-bit levels */
    }
    for (unsigned i=0;i<256;i++) {
        uint32_t v=palette[i]; unsigned r=(v>>16)&255, g=(v>>8)&255, b=v&255;
        unsigned dr=(r*63+127)/255, dg=(g*63+127)/255, db=(b*63+127)/255;
        shown[i]=((dr<<2)|(dr>>4))<<16 | ((dg<<2)|(dg>>4))<<8 | ((db<<2)|(db>>4));
    }
    entries[7]=0x00fd8003; memcpy(user,&entries[7],4);   /* 253,128,3 -> 255,130,4 */
    q=(struct ciuki_w32_display_args){.action=W32_DISPLAY_PALETTE,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=0,.first=7,.count=1};
    w32_display_call(&game_thread,&q); assert(!q.error);
    shown[7]=0x00ff8204;
    captures_are(shown,"six-bit DAC");
    dac_bits_now=8;
    unlease(); lease_extra=0;
    /* The desktop's own 8-bpp mode (no lease) still reads through the system palette. */
    free(capture_user); capture_user=0; capture_user_bytes=0;
    puts("PASS fx-gamesquit 8-bpp INDEX8 lease read-backs (SSH snapshot and desktop capture): system palette before "
         "the first load, then the colours on the DAC (refused load not shown, fade step shown, gamma applied, "
         "a six-bit DAC's 64 levels expanded as it shows them)");
}

/* --- fx-gamecursor2: the kernel's software pointer over a present lease ---
 * A leased mode without a hardware cursor (no accelerator, or one without
 * capability bit 1) answers the desktop's cursor requests with the software
 * pointer (fbdev.c "fx-gamecursor2", Windows 95 DDK "Cursor Support": the
 * DIB engine cursor). Checked through the production present paths: the
 * pointer is on the shown page over the program's pixels, every frame that
 * overlaps it (whole, damaged, direct, copy, flipped) leaves the program's
 * pixels exact under it (hiding it gives back exactly the frame), moves
 * restore the old place, screen reads exclude it, colour shapes blend,
 * indexed leases use the program's palette, and the revoke takes it away. */
static uint32_t cursor_argb[32*32];
static uint32_t cursor_mask[32], cursor_image[32];
static int32_t cursor_x, cursor_y;
static uint32_t cursor_w, cursor_h;
static bool cursor_on;
static int cursor_call(uint32_t op, uint32_t colour, int32_t x, int32_t y, uint32_t flags)
{
    struct ciuki_accel_request q={.size=sizeof(q),.operation=op,.generation=held.generation,.colour=colour,
        .background=0x000000,.rect={0,0,x,y,flags,0}};
    if (op==CIUKI_ACCEL_CURSOR_SET) {
        memcpy(q.cursor_mask,cursor_mask,sizeof(cursor_mask)); memcpy(q.cursor_image,cursor_image,sizeof(cursor_image));
        lcur_from_mono(cursor_mask,cursor_image,colour&0xffffffu,0,cursor_argb); cursor_w=cursor_h=32;
        if (flags&CIUKI_CURSOR_SET_SHOW) { cursor_x=x; cursor_y=y; cursor_on=true; } else cursor_on=false;
    } else if (op==CIUKI_ACCEL_CURSOR_MOVE) { cursor_x=x; cursor_y=y; }
    else if (op==CIUKI_ACCEL_CURSOR_SHOW) cursor_on=colour!=0;
    return fbdev_accel_request(&q);
}
static void cursor_shape(void)
{
    for (unsigned y=0;y<32;y++) {
        unsigned n=y<20 ? (y<12 ? y+1 : 12) : 0;
        cursor_mask[y]=n ? ~0u<<(32-n) : 0;
        cursor_image[y]=cursor_mask[y]&(y&1 ? 0x55555555u : 0xaaaaaaa0u);
    }
}
/* The picture the scanout must show: the program's frame (expected) with
 * the pointer composed over it, as an independent reference for the
 * opaque pixels (swdib_pack, or the nearest palette entry by brute force)
 * and the core's straight-alpha blend for translucent ones. */
static uint8_t *with_cursor;
static void cursor_reference(void)
{
    const struct fb_device *f=fbdev_get();
    size_t size=(size_t)f->pitch*f->height;
    free(with_cursor); with_cursor=malloc(size); assert(with_cursor);
    memcpy(with_cursor,expected,size);
    if (!cursor_on) return;
    bool indexed=lease_indexed(&layout,f);
    struct lcur_format fmt={.bytes=f->bpp/8,.red_size=f->red_size,.red_pos=f->red_pos,.green_size=f->green_size,
        .green_pos=f->green_pos,.blue_size=f->blue_size,.blue_pos=f->blue_pos,.palette=indexed ? palette : 0};
    for (uint32_t j=0;j<cursor_h;j++) for (uint32_t i=0;i<cursor_w;i++) {
        int64_t x=(int64_t)cursor_x+i, y=(int64_t)cursor_y+j;
        uint32_t v=cursor_argb[j*cursor_w+i];
        if (x<0 || y<0 || x>=f->width || y>=f->height || !(v>>24)) continue;
        uint8_t *p=with_cursor+(size_t)y*f->pitch+(size_t)x*fmt.bytes;
        uint32_t out;
        if ((v>>24)==255u && indexed) {
            uint32_t best=0, distance=UINT32_MAX;
            for (uint32_t k=0;k<256;k++) {
                int r=(int)((palette[k]>>16)&255)-(int)((v>>16)&255), g=(int)((palette[k]>>8)&255)-(int)((v>>8)&255),
                    b=(int)(palette[k]&255)-(int)(v&255);
                if ((uint32_t)(r*r+g*g+b*b)<distance) { distance=(uint32_t)(r*r+g*g+b*b); best=k; }
            }
            out=best;
        } else if ((v>>24)==255u) out=swdib_pack(f,v&0xffffffu);
        else out=lcur_compose(&fmt,lcur_load(p,fmt.bytes),v);
        lcur_store(p,fmt.bytes,out);
    }
}
static void cursor_page_is(uint32_t row, const char *what)
{
    const struct fb_device *f=fbdev_get();
    cursor_reference();
    const uint8_t *page=row ? flip_vram+(size_t)(row-f->height)*f->pitch : f->mapped;
    for (unsigned y=0;y<f->height;y++)
        for (unsigned x=0;x<f->width*(f->bpp/8);x++)
            if ((page[(size_t)y*f->pitch+x]^with_cursor[(size_t)y*f->pitch+x])&~reserved_bits(f,x)) {
                printf("FAIL fx-gamecursor2 %s: page %u row %u byte %u got %02x expected %02x (pointer %s at %d,%d)\n",what,row,y,x,
                       page[(size_t)y*f->pitch+x],with_cursor[(size_t)y*f->pitch+x],cursor_on ? "on" : "off",cursor_x,cursor_y);
                exit(1);
            }
}
#ifndef FLIP_VBE_FIXTURE
/* A driver with a hardware cursor and no rectangle engine (capability 2). */
static struct hw_cursor_model { unsigned sets, hides, shows; int shown, x, y; struct accel_cursor last; } hwc;
static unsigned hwc_caps(void *c) { (void)c; return 2; }
static int hwc_set(void *c, const struct accel_cursor *k) { (void)c; hwc.sets++; hwc.last=*k; return 0; }
static int hwc_move(void *c, int32_t x, int32_t y) { (void)c; hwc.x=x; hwc.y=y; return 0; }
static int hwc_show(void *c, bool show) { (void)c; if (show) hwc.shows++; else hwc.hides++; hwc.shown=show; return 0; }
static const struct accel_ops cursor_engine={.sync=fake_sync,.capabilities=hwc_caps,.cpu_ready=fake_ready,.stop=fake_stop,
    .cursor_set=hwc_set,.cursor_move=hwc_move,.cursor_show=hwc_show};
#endif
static void soft_cursor(void)
{
    cursor_shape();
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
    lease_mode(0x111,s,1);
    const struct fb_device *f=fbdev_get();
    assert(!acceleration && lsc.generation==held.generation);
    fill_source(); assert(!present(0,0)); reference(NULL); cursor_page_is(0,"first frame");
    /* The arrow shown at once: the program's pixels around it untouched. */
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,50,CIUKI_CURSOR_SET_SHOW));
    assert(lsc.sw && lsc.visible); cursor_page_is(0,"shown");
    /* Frames over it: damaged (overlapping, through the direct path), whole,
     * and one beside it; after each the pointer is on top of the new pixels. */
    assert(!present_damage(90,40,30,20) && !strcmp(record.path,"direct-damage")); cursor_page_is(0,"damage over it");
    assert(!present_damage(300,300,50,50)); cursor_page_is(0,"damage beside it");
    fill_source(); assert(!present(0,0)); reference(NULL); cursor_page_is(0,"whole frame under it");
    /* Hidden: exactly the program's frame (no save-under left stale). */
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SHOW,0,0,0,0)); cursor_page_is(0,"hidden");
    assert(!present_damage(95,45,10,10)); cursor_page_is(0,"frame while hidden");
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SHOW,1,0,0,0)); cursor_page_is(0,"shown again");
    /* Moves: the old place gets the program's pixels back. */
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,400,300,0)); cursor_page_is(0,"moved");
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,630,470,0)); cursor_page_is(0,"clipped at the corner");
    assert(!present_damage(620,460,20,20)); cursor_page_is(0,"frame at the corner");
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,-10,-12,0)); cursor_page_is(0,"clipped at the origin");
    /* The motion-time tracker moves it (drivers/pointer_track.c's call). */
    assert(!fbdev_cursor_track(held.generation,200,150)); cursor_x=200; cursor_y=150; cursor_page_is(0,"tracked");
    assert(lsc.stats.tracked==1);
    /* A screen read never contains it. */
    uint8_t *got=malloc((size_t)f->width*f->height*4); assert(got);
    assert(!fbdev_capture_rows(f->generation,0,f->height,got,f->width*f->height*4));
    for (unsigned y=0;y<f->height;y++) assert(!memcmp(got+(size_t)y*f->width*2,expected+(size_t)y*f->pitch,f->width*2));
    free(got);
    /* A colour pointer (CIUKI_ACCEL_CURSOR_ARGB): opaque, translucent and
     * clear pixels, 24x20, blended over the program's pixels. */
    uint32_t colour[24*20];
    for (unsigned j=0;j<20;j++) for (unsigned i=0;i<24;i++)
        colour[j*24+i]=i<8 ? 0xff20c040u : i<16 ? (j*12u+40u)<<24|0x00e01080u : 0;
    assert(!fbdev_cursor_argb(held.generation,250,120,24,20,true,colour));
    memcpy(cursor_argb,colour,sizeof(colour)); cursor_w=24; cursor_h=20; cursor_x=250; cursor_y=120; cursor_on=true;
    assert(lsc.stats.colour==1); cursor_page_is(0,"colour shown");
    assert(!present_damage(255,125,40,5)); cursor_page_is(0,"frame under the colour pointer");
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,260,130,0)); cursor_page_is(0,"colour moved");
    /* The 3D paths bracket their engine writes (display_present.c): the
     * pointer leaves the scanout, a move meanwhile only records the
     * position, and it returns where it is now. */
    fbdev_lease_cursor_exclude(held.generation);
    assert(lsc.excluded==1 && !lsc.page[0].drawn);
    cursor_on=false; cursor_page_is(0,"excluded for a 3D frame");
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,270,140,0)); cursor_page_is(0,"moved while excluded");
    fill_source(); assert(!present(0,0)); reference(NULL);   /* stands in for the engine's frame */
    fbdev_lease_cursor_include(held.generation);
    cursor_on=true; assert(!lsc.excluded); cursor_page_is(0,"back after the 3D frame");
#ifndef FLIP_VBE_FIXTURE
    {
        /* fx-glqual (upd12p: lease-cursor draws=0 errors=582/2183, all -EBUSY):
         * a Mesa client keeps its drawing claim and accel_inflight between
         * its requests (fbdev_render3d_park). Every pointer request, tracker
         * move and the include after each swap used to be refused then. Now
         * the pointer keeps its state under the parked claim, draws through
         * it only with its owner's proof that nothing queued writes the
         * scanout, and otherwise owes the shown page until the next proven
         * park or the claim's release. */
        static const struct accel_ops claim_engine={.sync=fake_sync,.capabilities=claim_caps,.cpu_ready=fake_ready,.stop=fake_stop};
        acceleration=&claim_engine;
        unsigned deferred=lsc.stats.deferred, paid=lsc.stats.paid, errors=lsc.stats.errors;
        assert(!fbdev_render3d_enter(held.generation));
        fbdev_render3d_park_screen(true); fbdev_render3d_park();   /* parked, proven: nothing queued on the scanout */
        /* A swap: the pointer leaves the screen through the parked claim. */
        fbdev_lease_cursor_exclude(held.generation);
        cursor_on=false; cursor_page_is(0,"excluded through a proven parked claim");
        assert(lsc.stats.errors==errors);
        /* The swap's blit is queued: the owner parks without the proof. */
        assert(!fbdev_render3d_resume(held.generation));
        fbdev_render3d_park_screen(false); fbdev_render3d_park();
        fbdev_lease_cursor_include(held.generation);
        cursor_page_is(0,"include owed, not drawn over a queued blit");
        assert(lsc.owed && lsc.stats.deferred==deferred+1 && lsc.stats.errors==errors);
        /* The desktop's move and the motion tracker meanwhile: accepted (no
         * EBUSY), the position kept, still owed. */
        assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,310,210,0));
        assert(!fbdev_cursor_track(held.generation,320,220)); cursor_x=320; cursor_y=220;
        assert(lsc.owed && lsc.stats.deferred==deferred+1 && lsc.x==320 && lsc.y==220);
        cursor_page_is(0,"moves recorded while owed");
        /* The display worker's poll: the blit completed, the owner parks with
         * the proof: the owed pointer is drawn at its current place. */
        assert(!fbdev_render3d_resume(held.generation));
        fbdev_render3d_park_screen(true); fbdev_render3d_park();
        cursor_on=true; cursor_page_is(0,"paid at the proven park");
        assert(!lsc.owed && lsc.stats.paid==paid+1);
        /* Under the proven parked claim a move draws at once. */
        assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,330,230,0)); cursor_page_is(0,"moved through a proven parked claim");
        /* Owed again, then the claim's release pays it. */
        assert(!fbdev_render3d_resume(held.generation));
        fbdev_render3d_park_screen(false); fbdev_render3d_park();
        assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,340,240,0));
        assert(lsc.owed && lsc.stats.deferred==deferred+2);
        assert(!fbdev_render3d_resume(held.generation));
        fbdev_render3d_leave();
        cursor_page_is(0,"paid at the claim's release");
        assert(!lsc.owed && lsc.stats.paid==paid+2 && lsc.stats.errors==errors);
        /* fx-q3scanout (owner decision 2026-12-04): the front buffer of an
         * exclusive full-screen GL client is the scanout, so its swap is a
         * queued engine copy over the whole screen that no PRESENT precedes
         * (fbdev_lease_cursor_exclude comes later, at the presentation). The
         * owner says so inside the claim that queued it
         * (fbdev_render3d_scanout_written): the pointer's saved pixels are
         * dropped unrestored and the pointer is owed. Without that, the
         * presentation's exclusion put the previous frame's pixels back over
         * the new frame under the pointer. */
        {
            const struct fb_device *f=fbdev_get();
            const size_t size=(size_t)f->pitch*f->height;
            unsigned excludes=lsc.stats.excludes, owed=lsc.stats.deferred, settled=lsc.stats.paid, faults=lsc.stats.errors;
            assert(!fbdev_render3d_enter(held.generation));
            fbdev_render3d_park_screen(true); fbdev_render3d_park();
            cursor_on=true; cursor_page_is(0,"shown before the swap"); assert(lsc.page[0].drawn);
            /* The client's control: a swap to the scanout, a frame that differs everywhere. */
            assert(!fbdev_render3d_resume(held.generation));
            for (size_t i=0;i<size;i++) expected[i]^=0x10;
            memcpy(f->mapped,expected,size);                       /* the engine's copy lands */
            fbdev_render3d_scanout_written();
            assert(!lsc.page[0].drawn && lsc.owed && lsc.stats.excludes==excludes+1 && lsc.stats.deferred==owed+1);
            fbdev_render3d_park_screen(false); fbdev_render3d_park();   /* the swap not proven complete */
            cursor_on=false; cursor_page_is(0,"the swap's frame, the pointer owed");
            /* The swap is proven complete: the proven park draws the pointer over the new frame. */
            assert(!fbdev_render3d_resume(held.generation));
            fbdev_render3d_park_screen(true); fbdev_render3d_park();
            cursor_on=true; cursor_page_is(0,"over the new frame at the proven park");
            assert(!lsc.owed && lsc.stats.paid==settled+1 && lsc.stats.errors==faults);
            /* The presentation (a publish: no copy) after the swap completed: its exclusion puts back the new
             * frame's own pixels, never the frame before (the saved pixels the swap made stale were dropped). */
            fbdev_lease_cursor_exclude(held.generation);
            cursor_on=false; cursor_page_is(0,"no pixel of the frame before under the pointer");
            fbdev_lease_cursor_include(held.generation);
            cursor_on=true; cursor_page_is(0,"back after the presentation"); assert(lsc.stats.errors==faults);
            assert(!fbdev_render3d_resume(held.generation));
            fbdev_render3d_leave();
            /* (the fixture's frame as it was: pointer off the screen, both images back, pointer on again) */
            fbdev_lease_cursor_exclude(held.generation);
            cursor_on=false; cursor_page_is(0,"excluded");
            for (size_t i=0;i<size;i++) expected[i]^=0x10;
            memcpy(f->mapped,expected,size);
            fbdev_lease_cursor_include(held.generation);
            cursor_on=true; cursor_page_is(0,"restored fixture frame"); assert(lsc.stats.errors==faults);
            puts("PASS fx-q3scanout lease pointer: a swap to the scanout queued inside the claim drops the saved pixels unrestored, "
                 "the proven park draws the pointer over the new frame, the presentation puts back that frame's pixels");
        }
        /* An engine request is still refused under a parked claim. */
        assert(!fbdev_render3d_enter(held.generation));
        fbdev_render3d_park_screen(true); fbdev_render3d_park();
        struct ciuki_accel_request fill={.size=sizeof(fill),.operation=CIUKI_ACCEL_FILL,.generation=held.generation,
            .rect={0,0,4,4,0,0}};
        assert(fbdev_accel_request(&fill)==-EBUSY);
        assert(!fbdev_render3d_resume(held.generation));
        fbdev_render3d_leave();
        acceleration=NULL;
        puts("PASS fx-glqual lease pointer under a parked 3D claim: exclude through the proven claim, include owed over a queued "
             "blit, desktop and tracker moves accepted and kept, paid at the proven park and at the claim's release, engine "
             "requests still refused");
    }
#endif
    /* Back to a two-colour shape, then a scaled CPU copy frame (convert). */
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,60,60,CIUKI_CURSOR_SET_SHOW)); cursor_page_is(0,"mono again");
#ifndef FLIP_VBE_FIXTURE
    /* A mode with a hardware cursor (capability bit 1): a colour pointer is
     * drawn in software with the hardware cursor hidden first; a two-colour
     * CURSOR_SET hands the pointer back (software pixels restored), and the
     * hardware cursor gets the exact colours (accel_cursor.exact_rgb). */
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SHOW,0,0,0,0)); cursor_page_is(0,"before the hardware cursor");
    acceleration=&cursor_engine; hwc=(struct hw_cursor_model){0};
    assert(!fbdev_cursor_argb(held.generation,250,120,24,20,true,colour));
    memcpy(cursor_argb,colour,sizeof(colour)); cursor_w=24; cursor_h=20; cursor_x=250; cursor_y=120; cursor_on=true;
    assert(lsc.sw && !hwc.hides && !hwc.shown); cursor_page_is(0,"colour over a hardware-cursor mode");
    struct ciuki_accel_request set={.size=sizeof(set),.operation=CIUKI_ACCEL_CURSOR_SET,.generation=held.generation,
        .colour=0x123456,.background=0x0a0b0c,.rect={0,0,70,80,CIUKI_CURSOR_SET_SHOW,0}};
    memcpy(set.cursor_mask,cursor_mask,sizeof(cursor_mask)); memcpy(set.cursor_image,cursor_image,sizeof(cursor_image));
    assert(!fbdev_accel_request(&set));
    cursor_on=false;
    assert(!lsc.sw && hwc.sets==1 && hwc.shown && hwc.x==70 && hwc.y==80);
    assert(hwc.last.exact_rgb && hwc.last.foreground_rgb==0x123456 && hwc.last.background_rgb==0x0a0b0c &&
           hwc.last.foreground==swdib_pack(f,0x123456));
    cursor_page_is(0,"hardware cursor: no software pixels left");
    assert(!fbdev_cursor_track(held.generation,90,91) && hwc.x==90 && hwc.y==91);   /* the tracker moves the hardware one */
    assert(!present_damage(60,70,40,40)); cursor_page_is(0,"frame under the hardware cursor");
    /* A colour shape now: the shown hardware cursor is hidden first, then
     * the software pointer draws it; a two-colour shape returns again. */
    unsigned hides=hwc.hides;
    assert(!fbdev_cursor_argb(held.generation,250,120,24,20,true,colour));
    memcpy(cursor_argb,colour,sizeof(colour)); cursor_w=24; cursor_h=20; cursor_x=250; cursor_y=120; cursor_on=true;
    assert(lsc.sw && hwc.hides==hides+1 && !hwc.shown); cursor_page_is(0,"colour replaces the hardware cursor");
    assert(!fbdev_accel_request(&set)); cursor_on=false;
    /* fx-hltrain round 2: the chip still holds this shape; it is shown, not loaded again. */
    assert(!lsc.sw && hwc.sets==1 && hwc.shown); cursor_page_is(0,"hardware cursor again");
    acceleration=NULL;
    cursor_on=true; cursor_x=60; cursor_y=60;
    lcur_from_mono(cursor_mask,cursor_image,0xffffffu,0,cursor_argb); cursor_w=cursor_h=32;
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,60,60,CIUKI_CURSOR_SET_SHOW)); cursor_page_is(0,"software again");
#endif
    /* Off a lease (another generation) the request is refused. */
    struct ciuki_accel_request stale={.size=sizeof(stale),.operation=CIUKI_ACCEL_CURSOR_MOVE,.generation=held.generation+1};
    assert(fbdev_accel_request(&stale)==-EAGAIN);
    assert(fbdev_cursor_argb(held.generation+1,0,0,1,1,true,colour)==-EAGAIN);
    assert(fbdev_cursor_argb(held.generation,0,0,33,1,true,colour)==-EINVAL);
    /* The revoke takes the pointer away (its pixels back) and ends the state. */
    unsigned draws=lsc.stats.draws;
    assert(draws>=10);
    unlease();
    assert(!lsc.generation && !lsc.page[0].drawn && !lsc.sw);
    /* No lease: the software pointer is not offered (the desktop draws its own). */
    assert(fbdev_cursor_argb(fbdev_get()->generation,0,0,1,1,true,colour)==-EOPNOTSUPP);
    struct ciuki_accel_request plain={.size=sizeof(plain),.operation=CIUKI_ACCEL_CURSOR_MOVE,.generation=fbdev_get()->generation};
    assert(fbdev_accel_request(&plain)==-EOPNOTSUPP);
    /* Scale 2: the convert path writes bands through present_native_rows. */
    struct ciuki_present_surface small={320,240,640,320*240*2,CIUKI_PRESENT_RGB565};
    lease_mode(0x111,small,2);
    fill_source(); assert(!present(0,0)); reference(NULL);
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,321,239,CIUKI_CURSOR_SET_SHOW)); cursor_page_is(0,"scaled lease");
    fill_damage(150,110,40,40); assert(!present(pack(110,150),pack(40,40))); reference(NULL);
    assert(!strcmp(record.path,"convert-damage")); cursor_page_is(0,"scaled damage over it");
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SHOW,0,0,0,0)); cursor_page_is(0,"scaled hidden");
    unlease();
    free(with_cursor); with_cursor=0;
    printf("PASS fx-gamecursor2 software pointer: shown over the lease without a hardware cursor, exact program pixels "
           "under it after direct/whole/damaged/scaled frames and moves, clipped edges, tracker moves, captures exclude it, "
           "colour ARGB blended, revoke removes it, refused off the lease (draws=%u)\n",draws);
}
/* An INDEX8 lease: the pointer's colours are the nearest entries of the
 * program's palette, and change with it. */
static void soft_cursor_indexed(void)
{
    cursor_shape();
    lease_extra=0x105;
    lease_mode(0x105,(struct ciuki_present_surface){640,480,640,640*480,CIUKI_PRESENT_INDEX8},1);
    assert(lsc.indexed);
    for (unsigned i=0;i<256;i++) { uint32_t c=rnd()&0xffffff; if (i==7) c=0xf8f8f0; if (i==9) c=0x080810; memcpy(user+i*4,&c,4); }
    struct ciuki_w32_display_args q={.action=W32_DISPLAY_PALETTE,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=0,.first=0,.count=256};
    w32_display_call(&game_thread,&q); assert(!q.error);
    /* An indexed scanout shows the program's indices unchanged (indexed_lease). */
    fill_source(); assert(!present(0,0)); memcpy(expected,user_frame,640*480);
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,10,10,CIUKI_CURSOR_SET_SHOW)); cursor_page_is(0,"indexed");
    const struct fb_device *f=fbdev_get();
    assert(f->mapped[(size_t)10*f->pitch+10]==7 || f->mapped[(size_t)10*f->pitch+10]==9);
    /* A fade step: entries 7 and 9 swap; the pointer follows the palette. */
    uint32_t swap[2]={0x080810,0xf8f8f0}; memcpy(user+7*4,&swap[0],4); memcpy(user+9*4,&swap[1],4);
    q.first=7; q.count=3; memcpy(user,user+7*4,12);
    w32_display_call(&game_thread,&q); assert(!q.error);
    cursor_page_is(0,"indexed after SetEntries");
    assert(!present_damage(0,0,40,40)); memcpy(expected,user_frame,640*480); cursor_page_is(0,"indexed frame under it");
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SHOW,0,0,0,0)); cursor_page_is(0,"indexed hidden");
    unlease(); lease_extra=0;
    puts("PASS fx-gamecursor2 indexed lease: the software pointer's colours are the nearest entries of the program's palette, redrawn after SetEntries");
}
/* Page flipping with the software pointer: the page about to be shown gets
 * the pointer before the flip, a hidden page's old pointer goes before it
 * is shown again, frames under it stay exact on both pages ("engine":
 * the second page through the capture window; "vbe": the CPU alias). */
static void soft_cursor_flip(void)
{
    cursor_shape();
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
#ifdef FLIP_VBE_FIXTURE
    reserve_hook=alias_reserve; replace_hook=alias_replace;
    const char *method="vbe";
#else
    const char *method="engine";
#endif
    lease_mode(0x111,s,1);
#ifndef FLIP_VBE_FIXTURE
    const struct fb_device *f=fbdev_get();
    flip_vram=calloc(1,(size_t)f->pitch*(f->height+32)); assert(flip_vram);
    acceleration=&fake_engine; reserve_hook=capture_reserve;
#endif
    flip_row_shown=flip_calls=0;
    fill_source(); assert(!present(0,0)); reference(NULL);
    assert(!strcmp(record.path,"flip") && flip_row_shown==480);
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,100,CIUKI_CURSOR_SET_SHOW));
    cursor_page_is(480,"flip: shown");
    static const unsigned rects[][4]={{90,90,40,40},{0,0,640,480},{300,300,20,20},{110,105,3,3},{95,95,50,50},
                                      {500,10,10,10},{0,0,1,1},{100,100,32,32}};
    for (unsigned i=0;i<8;i++) {
        if (i==2) assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,305,295,0));
        if (i==5) assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,98,101,0));
        if (i==1) { fill_source(); assert(!present(0,0)); reference(NULL); }
        else assert(!present_damage(rects[i][0],rects[i][1],rects[i][2],rects[i][3]));
        assert(!strncmp(record.path,"flip",4));
        cursor_page_is(flip_row_shown,"flip: frame with the pointer");
    }
    /* Hidden: the shown page at once, then each page as it is shown again. */
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SHOW,0,0,0,0)); cursor_page_is(flip_row_shown,"flip: hidden");
    assert(!present_damage(400,400,5,5)); cursor_page_is(flip_row_shown,"flip: first page after hiding");
    assert(!present_damage(410,400,5,5)); cursor_page_is(flip_row_shown,"flip: second page after hiding");
    /* Shown again; the lease turns to the 3D path: row 0 shows it. */
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SHOW,1,0,0,0)); cursor_page_is(flip_row_shown,"flip: shown again");
    lease_render3d=true;
    assert(!present_damage(30,30,5,5) && flip_row_shown==0 && !lease_flip.row);
    cursor_page_is(0,"flip stopped: row 0");
    lease_render3d=false;
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SHOW,0,0,0,0)); cursor_page_is(0,"flip stopped: hidden");
    unlease();
#ifndef FLIP_VBE_FIXTURE
    free(flip_vram); flip_vram=0; reserve_hook=0;
#else
    reserve_hook=0; replace_hook=0;
#endif
    free(with_cursor); with_cursor=0;
    printf("PASS fx-gamecursor2 software pointer with page flips (%s): on every shown page over the newest frame, "
           "stale pointers removed before a page is shown again, row 0 after the flip stops\n",method);
}
#ifndef FLIP_VBE_FIXTURE
/* --- fx-hlcursor: the lease's pointer evidence and the parked 3D claim ---
 * T23 upd12p (Half-Life's launcher menu, 640x480x16 Savage lease): the
 * first two-colour shape was drawn in software (the Savage owner was not
 * back yet), every later one went to the hardware cursor, and the record
 * counted only the software share; a lease the hardware cursor showed
 * alone left no record. Quake III's 3D leases: every pointer request and
 * every post-swap redraw was refused busy by the 3D client's parked claim
 * (desktop refused=214..238, kernel errors=2183..9771, draws=0). The
 * display driver's MoveCursor runs at mouse-interrupt time (Windows 3.1 DDK
 * MoveCursor); the Savage hardware cursor is CRTC registers and its own
 * image area (xf86-video-savage 2.3.9 savage_cursor.c), no engine state. */
static unsigned parked_syncs;
static int parked_sync(void *c) { (void)c; parked_syncs++; return 0; }
static const struct accel_ops parked_sw={.sync=parked_sync,.capabilities=fake_caps,.cpu_ready=fake_ready,.stop=fake_stop};
static const struct accel_ops parked_hw={.sync=parked_sync,.capabilities=hwc_caps,.cpu_ready=fake_ready,.stop=fake_stop,
    .cursor_set=hwc_set,.cursor_move=hwc_move,.cursor_show=hwc_show};
/* fbdev_render3d_enter then fbdev_render3d_park, as savage3d_owner.c
 * mesa_park leaves them (screen_idle: its fbdev_render3d_park_screen). */
static void park_claim(bool screen_idle)
{
    accel_inflight=true; render3d_parked=true; render3d_park_screen=screen_idle; render3d_pin_acceleration=acceleration;
    __atomic_store_n(&drawing,PRESENT_BUSY,__ATOMIC_RELEASE);
}
static void unpark_claim(void)
{
    accel_inflight=false; render3d_parked=false; render3d_park_screen=false; render3d_pin_acceleration=0;
    __atomic_store_n(&drawing,0,__ATOMIC_RELEASE);
}
static struct ciuki_accel_request mono_set(int32_t x, int32_t y)
{
    struct ciuki_accel_request q={.size=sizeof(q),.operation=CIUKI_ACCEL_CURSOR_SET,.generation=held.generation,
        .colour=0xffffff,.background=0,.rect={0,0,x,y,CIUKI_CURSOR_SET_SHOW,0}};
    memcpy(q.cursor_mask,cursor_mask,sizeof(cursor_mask)); memcpy(q.cursor_image,cursor_image,sizeof(cursor_image));
    return q;
}
static void lease_cursor_parked_3d(void)
{
    cursor_shape();
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
    /* 1. Hardware evidence: the software pointer first (no driver yet), then
     *    the Savage owner is back and a two-colour shape hands it over. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,50,CIUKI_CURSOR_SET_SHOW)); cursor_page_is(0,"evidence: software first");
    acceleration=&parked_hw; hwc=(struct hw_cursor_model){0};
    struct ciuki_accel_request set=mono_set(120,60);
    assert(!fbdev_accel_request(&set)); cursor_on=false;
    assert(!lsc.sw && lsc.hw_visible && hwc.shown && hwc.x==120 && lsc.stats.hw_shapes==1 && lsc.stats.hw_shows==1);
    cursor_page_is(0,"evidence: handed to the hardware cursor");
    struct ciuki_accel_request move={.size=sizeof(move),.operation=CIUKI_ACCEL_CURSOR_MOVE,.generation=held.generation,.rect={0,0,300,200,0,0}};
    assert(!fbdev_accel_request(&move) && hwc.x==300 && lsc.stats.hw_moves==1);
    assert(!fbdev_cursor_track(held.generation,310,210) && hwc.x==310 && lsc.stats.hw_tracked==1);
    lease_cursor_hw_record[0]=0;
    acceleration=NULL; unlease();
    assert(strstr(lease_cursor_hw_record,"hw_shapes=1 hw_shows=1 hw_hides=0 hw_moves=1 hw_tracked=1 parked=0 busy=0") &&
           strstr(lease_cursor_hw_record,"final=hw"));
    /* A lease the hardware cursor showed alone has its record too. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=&parked_hw; hwc=(struct hw_cursor_model){0};
    set=mono_set(10,10); assert(!fbdev_accel_request(&set) && hwc.shown && !lsc.stats.shapes);
    struct ciuki_accel_request hide={.size=sizeof(hide),.operation=CIUKI_ACCEL_CURSOR_SHOW,.generation=held.generation,.colour=0};
    assert(!fbdev_accel_request(&hide) && !hwc.shown && lsc.stats.hw_hides==1);
    lease_cursor_hw_record[0]=0;
    acceleration=NULL; unlease();
    assert(strstr(lease_cursor_hw_record,"hw_shapes=1 hw_shows=1 hw_hides=1") && strstr(lease_cursor_hw_record,"final=none"));

    /* 2. The hardware cursor while a 3D client's claim is parked: register
     *    writes under the presenter, no engine synchronisation, no busy. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=&parked_hw; hwc=(struct hw_cursor_model){0};
    park_claim(false);
    unsigned syncs=parked_syncs;
    set=mono_set(40,30); assert(!fbdev_accel_request(&set) && hwc.shown && hwc.x==40 && hwc.y==30);
    move.rect.dst_x=50; move.rect.dst_y=35; assert(!fbdev_accel_request(&move) && hwc.x==50);
    assert(!fbdev_cursor_track(held.generation,60,45) && hwc.x==60 && hwc.y==45);
    assert(!fbdev_accel_request(&hide) && !hwc.shown);
    assert(parked_syncs==syncs && lsc.stats.parked==4 && !lsc.stats.busy);
    /* Every other display request stays refused by the claim. */
    struct ciuki_accel_request fill={.size=sizeof(fill),.operation=CIUKI_ACCEL_FILL,.generation=held.generation,.rect={0,0,0,0,8,8}};
    assert(fbdev_accel_request(&fill)==-EBUSY);
    /* A claim inside a request (not parked) still refuses the pointer, counted. */
    render3d_parked=false;
    assert(fbdev_accel_request(&move)==-EBUSY && fbdev_cursor_track(held.generation,1,1)==-EBUSY && lsc.stats.busy==2);
    unpark_claim();
    acceleration=NULL; unlease();

    /* 3. The software pointer (a driver without a hardware cursor) while a 3D
     *    client's claim is parked: the request is answered and the position
     *    kept; the pixels wait until the claim proves its queued commands no
     *    longer write the scanout, then go through the borrowed claim
     *    without synchronising the client's engine. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=&parked_sw;
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,50,CIUKI_CURSOR_SET_SHOW)); cursor_page_is(0,"3D: shown before the claim");
    park_claim(false);
    syncs=parked_syncs;
    unsigned deferred=lsc.stats.deferred, errors=lsc.stats.errors;
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,200,120,0));
    assert(lsc.x==200 && lsc.y==120 && lsc.stats.deferred==deferred+1);
    cursor_x=100; cursor_y=50; cursor_page_is(0,"3D: no pixel while the claim may write the scanout");
    assert(!fbdev_cursor_track(held.generation,210,130) && lsc.x==210 && lsc.stats.tracked==1);
    cursor_page_is(0,"3D: tracked, pixels still waiting");
    /* A 3D frame while the claim may still write the scanout: the exclusion
     * drops the save-under (the engine's frame covers the pointer), the
     * include after it cannot draw yet, and neither is an error (each was
     * one per frame). The frame stands in for the engine's swap. */
    fbdev_lease_cursor_exclude(held.generation);
    render3d_park_screen=true; fill_source(); assert(!present(0,0)); reference(NULL); render3d_park_screen=false;
    fbdev_lease_cursor_include(held.generation);
    assert(lsc.stats.errors==errors && !lsc.excluded && !lsc.page[0].drawn);
    cursor_on=false; cursor_page_is(0,"3D: the engine's frame, pointer waiting"); cursor_on=true;
    render3d_park_screen=true;   /* the client's copies are complete */
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,220,140,0)); cursor_page_is(0,"3D: drawn through the idle parked claim");
    /* The 3D frame bracket (display_present.c): out before the engine
     * writes, back over the new frame, through the borrowed claim. */
    fbdev_lease_cursor_exclude(held.generation);
    cursor_on=false; cursor_page_is(0,"3D: excluded through the idle claim"); cursor_on=true;
    fill_source(); assert(!present(0,0)); reference(NULL);   /* stands in for the engine's frame (a borrowed CPU present) */
    fbdev_lease_cursor_include(held.generation); cursor_page_is(0,"3D: back over the engine's frame");
    assert(!fbdev_cursor_track(held.generation,230,150)); cursor_x=230; cursor_y=150; cursor_page_is(0,"3D: tracked through the idle claim");
    /* A borrowed CPU frame over it: exact pixels, no engine synchronisation (the band writers synchronised the client's engine before). */
    assert(!present_damage(225,145,20,20)); cursor_page_is(0,"3D: borrowed frame over it");
    assert(parked_syncs==syncs && lsc.stats.errors==errors && !lsc.stats.busy);
    /* Hidden while the claim may write the scanout: answered, drawn away at the next frame after the release. */
    render3d_park_screen=false;
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SHOW,0,0,0,0) && !lsc.visible);
    cursor_on=true; cursor_page_is(0,"3D: still on screen while busy");
    unpark_claim();
    assert(!present_damage(500,400,10,10)); cursor_on=false; cursor_page_is(0,"3D: hidden at the next frame");
    assert(lsc.stats.parked==5);   /* two moves, two tracker moves, one hide */
    lease_cursor_hw_record[0]=0;
    acceleration=NULL; unlease();
    assert(strstr(lease_cursor_hw_record,"final=none") && strstr(lease_cursor_hw_record," busy=0 "));
    free(with_cursor); with_cursor=0;
    puts("PASS fx-hlcursor lease pointer: hardware share and final pointer recorded, hardware-only leases recorded, "
         "hardware cursor and software pointer answered through a parked 3D claim (pixels only once the scanout is idle, "
         "the client's engine never synchronised), no error when nothing needs drawing");
}
/* --- fx-hltrain: the hardware cursor takes over the pointer of a lease ---
 * Trial upd13h boot 128, Half-Life's launcher (640x480x16 Savage lease):
 * "lease-cursor token=7880 software=1 shapes=1 ... tracked=251 draws=379
 * restores=379 excludes=165" beside "lease-cursor-hw ... hw_shapes=42 ...
 * final=hw". The desktop sets the pointer at the grant, before the leased
 * mode's accelerator is ready, so the first shape was a software pointer
 * until the program changed the cursor; every frame over it removed and
 * redrew it (the owner: "the cursor blinks from Half-Life's start"). */
static int hwc_refuse_set(void *c, const struct accel_cursor *k) { (void)c; (void)k; return -EIO; }
static const struct accel_ops refusing_hw={.sync=parked_sync,.capabilities=hwc_caps,.cpu_ready=fake_ready,.stop=fake_stop,
    .cursor_set=hwc_refuse_set,.cursor_move=hwc_move,.cursor_show=hwc_show};
#ifndef FLIP_VBE_FIXTURE
/* fx-hlmenu4: the flip engine with a hardware cursor that arrives later. */
static bool flip_hw_cursor;
static unsigned flip_cursor_caps(void *c) { (void)c; return flip_hw_cursor ? 3u : 1u; }
static const struct accel_ops flip_cursor_engine={.sync=fake_sync,.capabilities=flip_cursor_caps,.cpu_ready=fake_ready,
    .stop=fake_stop,.write_rect=fake_write,.offscreen=fake_offscreen,.wait_vblank=fake_vblank,.flip=fake_flip,
    .panic_home=fake_panic_home,.cursor_set=hwc_set,.cursor_move=hwc_move,.cursor_show=hwc_show};
/* The pointer's rectangle of a page against the newest frame without it. */
static void cursor_box_clean(uint32_t row, int32_t x0, int32_t y0, const char *what)
{
    const struct fb_device *f=fbdev_get();
    const uint8_t *page=row ? flip_vram+(size_t)(row-f->height)*f->pitch : f->mapped;
    unsigned b=f->bpp/8;
    for (int32_t y=y0;y<y0+(int32_t)cursor_h && y<(int32_t)f->height;y++)
        for (unsigned x=(unsigned)x0*b;x<((unsigned)x0+cursor_w)*b && x<f->width*b;x++)
            if ((page[(size_t)y*f->pitch+x]^expected[(size_t)y*f->pitch+x])&~reserved_bits(f,x)) {
                printf("FAIL fx-hlmenu4 %s: page %u row %d byte %u got %02x expected %02x\n",what,row,y,x,
                       page[(size_t)y*f->pitch+x],expected[(size_t)y*f->pitch+x]);
                exit(1);
            }
}
/* T23 upd13r boot 151 (Half-Life's launcher, 640x480x16 Savage lease
 * 6735): "lease-cursor ... software=1 ... draws=1 restores=1" beside
 * "lease-cursor-hw ... final=hw promoted=1". A software pointer drawn on
 * both pages of a flip before the hardware cursor took it over: promotion
 * restores the save-under of the page on screen and of the back page, so
 * the next flip to the back page shows one pointer, the hardware one. */
static void lease_cursor_promoted_flip(void)
{
    cursor_shape();
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
    lease_mode(0x111,s,1);
    const struct fb_device *f=fbdev_get();
    flip_vram=calloc(1,(size_t)f->pitch*(f->height+32)); assert(flip_vram);
    flip_hw_cursor=false; acceleration=&flip_cursor_engine; reserve_hook=capture_reserve;
    flip_row_shown=flip_calls=0;
    fill_source(); assert(!present(0,0)); reference(NULL);
    assert(!strcmp(record.path,"flip") && flip_row_shown==480);
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,100,CIUKI_CURSOR_SET_SHOW) && lsc.sw && lsc.mono);
    cursor_x=100; cursor_y=100; cursor_on=true; cursor_page_is(480,"promotion flip: software on the second page");
    /* A frame elsewhere goes to row 0, which gets the pointer before it is shown. */
    assert(!present_damage(500,10,10,10) && flip_row_shown==0);
    cursor_page_is(0,"promotion flip: software on row 0");
    assert(lsc.page[0].drawn && lsc.page[1].drawn);
    /* The accelerator's hardware cursor is ready: the next motion promotes. */
    flip_hw_cursor=true; hwc=(struct hw_cursor_model){0};
    assert(!fbdev_cursor_track(held.generation,110,60));
    assert(!lsc.sw && hwc.sets==1 && hwc.shown && hwc.x==110 && hwc.y==60 && lsc.stats.promoted==1);
    assert(!lsc.page[0].drawn && !lsc.page[1].drawn);
    cursor_on=false;
    cursor_page_is(0,"promotion flip: the shown page without the software pointer");
    cursor_box_clean(480,100,100,"promotion flip: the back page without the software pointer");
    acceleration=NULL; unlease();
    free(flip_vram); flip_vram=0; reserve_hook=0; flip_hw_cursor=false;
    free(with_cursor); with_cursor=0; cursor_on=true;
    puts("PASS fx-hlmenu4 promotion: the software pointer's save-under is restored on the shown page and the flip's back page when the hardware cursor takes it over");
}
#endif
#ifndef FLIP_VBE_FIXTURE
/* fx-hlmenu4 round 2 (lead decision 2): the lease's pointer during the
 * accelerator's start after a grant. T23 upd13r boot 151, Half-Life's
 * launcher lease 31239: "savage ready us=1523157" after the grant, the
 * pointer requests and tracker moves refused -EBUSY meanwhile ("busy=149",
 * the desktop's "lease-pointer ... refused=6 last_error=-16"). They are now
 * kept (the latest shape, position and visibility win) and applied once the
 * accelerator is ready; nothing is drawn in software meanwhile. */
static void lease_cursor_queued_start(void)
{
    cursor_shape();
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
    /* 1. The start of boot 151: no driver yet, then the driver's set-up,
     *    then ready. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=NULL; accel_initializing=true; hwc=(struct hw_cursor_model){0};
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,320,240,CIUKI_CURSOR_SET_SHOW));   /* the desktop's grant-time SET */
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,200,120,0));
    assert(!fbdev_cursor_track(held.generation,210,130));
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SHOW,0,0,0,0) && !cursor_call(CIUKI_ACCEL_CURSOR_SHOW,1,0,0,0));
    acceleration=&parked_hw;   /* adapter->start returned; accel_initializing stays until the marker clears */
    struct ciuki_accel_request move={.size=sizeof(move),.operation=CIUKI_ACCEL_CURSOR_MOVE,.generation=held.generation,.rect={0,0,220,140,0,0}};
    assert(!fbdev_accel_request(&move));
    assert(lsc.stats.queued==6 && !lsc.stats.busy && !lsc.stats.shapes && !lsc.stats.draws && !lsc.sw && !hwc.sets);
    cursor_on=false; cursor_page_is(0,"queued start: nothing drawn while the accelerator starts");
    accel_ready();
    assert(hwc.sets==1 && hwc.shown && hwc.x==220 && hwc.y==140 && !lsc.sw && lsc.hw_visible);
    assert(!memcmp(hwc.last.mask,cursor_mask,sizeof(cursor_mask)) && hwc.last.foreground_rgb==0xffffff);
    assert(lsc.stats.replayed==1 && lsc.stats.hw_shapes==1 && lsc.stats.hw_shows==1 && !lsc.stats.draws && !lsc.stats.promoted);
    cursor_page_is(0,"queued start: the hardware cursor only");
    move.rect.dst_x=230; assert(!fbdev_accel_request(&move) && hwc.x==230 && hwc.sets==1 && lsc.stats.replayed==1);
    lease_cursor_hw_record[0]=lease_cursor_kept_record[0]=0;
    acceleration=NULL; unlease();
    assert(strstr(lease_cursor_hw_record," busy=0 ") && strstr(lease_cursor_kept_record,"queued=6/1") &&
           strstr(lease_cursor_hw_record,"final=hw"));
    /* 2. Hidden last: the shape is loaded hidden. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=&parked_hw; accel_initializing=true; hwc=(struct hw_cursor_model){0};
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,320,240,CIUKI_CURSOR_SET_SHOW));
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SHOW,0,0,0,0));
    accel_ready();
    assert(hwc.sets==1 && !hwc.shown && !lsc.hw_visible && lsc.stats.replayed==1);
    acceleration=NULL; unlease();
    /* 3. A busy drawing claim at the ready keeps the state for the next
     *    tracker move, which applies it first. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=&parked_hw; accel_initializing=true; hwc=(struct hw_cursor_model){0};
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,100,CIUKI_CURSOR_SET_SHOW));
    __atomic_store_n(&drawing,PRESENT_BUSY,__ATOMIC_RELEASE);
    accel_ready();
    assert(!hwc.sets && !lsc.stats.replayed && lsc_queue.generation==held.generation);
    __atomic_store_n(&drawing,0,__ATOMIC_RELEASE);
    assert(!fbdev_cursor_track(held.generation,150,90));
    assert(hwc.sets==1 && hwc.shown && hwc.x==150 && hwc.y==90 && lsc.stats.replayed==1 && !lsc_queue.generation);
    acceleration=NULL; unlease();
    /* 4. A start that ends without a hardware cursor (a failed start, a
     *    software-only driver): the next motion draws the software pointer
     *    with the kept shape at its position. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=NULL; accel_initializing=true;
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,50,CIUKI_CURSOR_SET_SHOW));
    accel_initializing=false;   /* accel_defer / a binding refusal: no apply at that point */
    assert(!fbdev_cursor_track(held.generation,140,70));
    assert(lsc.sw && lsc.visible && lsc.stats.replayed==1 && lsc.stats.shapes==1);
    cursor_x=140; cursor_y=70; cursor_on=true; cursor_page_is(0,"queued start: software pointer after a start without hardware cursor");
    acceleration=NULL; unlease();
    /* 5. A lease that ends during the start applies nothing to the next one;
     *    another generation's request is still refused. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=&parked_hw; accel_initializing=true; hwc=(struct hw_cursor_model){0};
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,50,CIUKI_CURSOR_SET_SHOW));
    move.generation=held.generation+1u; assert(fbdev_accel_request(&move)==-EBUSY && lsc.stats.queued==1);
    /* The revoke's mode set waits for the start; a start deferred by it
     * (accel_defer) applies nothing, and the lease's end forgets the state. */
    accel_initializing=false;
    acceleration=NULL; unlease();
    assert(!lsc_queue.generation);
    lease_mode(0x111,s,1);
    acceleration=&parked_hw; accel_initializing=true;
    accel_ready();
    assert(!hwc.sets && !lsc.stats.replayed && !lsc.stats.queued);
    acceleration=NULL; unlease();
    free(with_cursor); with_cursor=0; cursor_on=true;
    puts("PASS fx-hlmenu4 round 2 queued start: the lease's pointer requests and tracker moves during the accelerator's "
         "start are kept (latest shape, position and visibility), applied at its ready or the next request, kept again "
         "when busy, never refused busy, nothing drawn meanwhile; lease-cursor-hw queued=Q/R");
}
#endif
#ifndef FLIP_VBE_FIXTURE
/* fx-hlmenu4 round 4: the review of rounds 1-3 (SHIP WITH FIXES), F3-F5
 * and F7, on the kept pointer of the accelerator's start and on the
 * promotion. Each part fails on the round-3 code. */
static void lease_cursor_round4(void)
{
    cursor_shape();
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
    /* F4, busy: the replay at the ready meets a busy drawing claim; the
     *    claim's end applies it (before: only the next request or motion). */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=&parked_hw; accel_initializing=true; hwc=(struct hw_cursor_model){0};
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,100,CIUKI_CURSOR_SET_SHOW));
    __atomic_store_n(&drawing,PRESENT_BUSY,__ATOMIC_RELEASE);
    accel_ready();
    assert(!hwc.sets && lsc_queue.generation==held.generation && lsc.stats.kept_busy==1);
    kmutex_lock(&presenter); accel_inflight=true; fbdev_render3d_leave();   /* the claim ends */
    assert(hwc.sets==1 && hwc.shown && hwc.x==100 && hwc.y==100 && lsc.stats.replayed==1 && !lsc_queue.generation);
    acceleration=NULL; unlease();
    /* F3: a colour pointer after a busy replay: the kept two-colour state is
     *    dropped, the next motion does not take the pointer back to the
     *    hardware cursor with the old shape. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=&parked_hw; accel_initializing=true; hwc=(struct hw_cursor_model){0};
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,100,CIUKI_CURSOR_SET_SHOW));
    __atomic_store_n(&drawing,PRESENT_BUSY,__ATOMIC_RELEASE);
    accel_ready();
    __atomic_store_n(&drawing,0,__ATOMIC_RELEASE);
    assert(lsc_queue.generation==held.generation && !hwc.sets);
    static uint32_t argb4[32*32];
    for (unsigned i=0;i<32*32;i++) argb4[i]=0xff000000u|(i*2246822519u>>8);
    assert(!fbdev_cursor_argb(held.generation,120,80,32,32,true,argb4) && lsc.sw && !lsc.mono);
    assert(!lsc_queue.generation);
    assert(!fbdev_cursor_track(held.generation,130,90));
    printf("TRACE fx-hlmenu4 round 4 F3: colour pointer kept: sw=%d hw_sets=%u replayed=%u\n",lsc.sw,hwc.sets,lsc.stats.replayed);
    assert(lsc.sw && !hwc.sets && !lsc.stats.replayed && lsc.stats.colour==1);
    acceleration=NULL; unlease();
    /* F4, not busy: the hardware cursor refuses the kept shape (-EIO). The
     *    failure is counted, retried at the next motions (LSC_QUEUE_TRIES),
     *    and reported: the desktop's next MOVE gets -ESTALE once (it then
     *    sends the shape again, apps/desktop/compositor.c). */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=&refusing_hw; accel_initializing=true; hwc=(struct hw_cursor_model){0};
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,100,CIUKI_CURSOR_SET_SHOW));
    accel_ready();
    assert(lsc.stats.kept_lost==1 && lsc.stats.errors==1 && lsc.stats.last_error==-EIO && lsc_resend==held.generation &&
           lsc_queue.generation==held.generation);
    assert(!fbdev_cursor_track(held.generation,105,100) && lsc.stats.kept_lost==2 && lsc_queue.generation);
    assert(!fbdev_cursor_track(held.generation,110,100) && lsc.stats.kept_lost==3 && !lsc_queue.generation);
    assert(!fbdev_cursor_track(held.generation,115,100) && lsc.stats.kept_lost==3);   /* tried 3 times, then left to the desktop */
    struct ciuki_accel_request hide={.size=sizeof(hide),.operation=CIUKI_ACCEL_CURSOR_SHOW,.generation=held.generation,.colour=0};
    assert(!fbdev_accel_request(&hide) && lsc_resend==held.generation);   /* a hide stands */
    assert(cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,120,100,0)==-ESTALE && !lsc_resend && lsc.stats.kept_stale==1);
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,125,100,0) && lsc.stats.kept_stale==1);
    lease_cursor_kept_record[0]=0;
    acceleration=NULL; unlease();
    assert(strstr(lease_cursor_kept_record,"queued=1/0 busy=0 lost=3 stale=1"));
    /* F4: a retry that reaches the screen clears the report. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=&refusing_hw; accel_initializing=true; hwc=(struct hw_cursor_model){0};
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,100,CIUKI_CURSOR_SET_SHOW));
    accel_ready();
    assert(lsc.stats.kept_lost==1 && lsc_resend==held.generation);
    acceleration=&parked_hw;   /* the next attempt succeeds */
    assert(!fbdev_cursor_track(held.generation,140,100) && hwc.sets==1 && hwc.shown && !lsc_resend && lsc.stats.replayed==1);
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,150,100,0) && !lsc.stats.kept_stale);
    /* F7: the -hw line stays whole with every counter at its widest, and
     * the kept line carries routed= and queued=. */
    lsc.stats.hw_shapes=lsc.stats.hw_shows=lsc.stats.hw_hides=lsc.stats.hw_moves=lsc.stats.hw_tracked=UINT32_MAX;
    lsc.stats.parked=lsc.stats.busy=lsc.stats.deferred=lsc.stats.promoted=lsc.stats.hw_same=UINT32_MAX;
    lsc.stats.queued=lsc.stats.replayed=lsc.stats.kept_busy=lsc.stats.kept_lost=lsc.stats.kept_stale=UINT32_MAX;
    lease_cursor_hw_record[0]=lease_cursor_kept_record[0]=0;
    acceleration=NULL; unlease();
    printf("TRACE fx-hlmenu4 round 4 F7: -hw %zu bytes, -kept %zu bytes\n",strlen(lease_cursor_hw_record),strlen(lease_cursor_kept_record));
    assert(strlen(lease_cursor_hw_record)<255 && strstr(lease_cursor_hw_record,"same=4294967295"));
    assert(!strstr(lease_cursor_hw_record,"routed=") && !strstr(lease_cursor_hw_record,"queued="));
    assert(strstr(lease_cursor_kept_record," routed=") &&
           strstr(lease_cursor_kept_record,"queued=4294967295/4294967295 busy=4294967295 lost=4294967295 stale=4294967295"));
    free(with_cursor); with_cursor=0; cursor_on=true;
    puts("PASS fx-hlmenu4 round 4 kept pointer: a busy replay is applied at the claim's end, a colour pointer drops the "
         "kept two-colour state, a failed replay is counted, retried and reported (-ESTALE) to the desktop; "
         "lease-cursor-kept carries routed= and queued=");
}
/* fx-hlmenu4 round 4 (review F5): the flip's second page taken without a
 * new one (fbdev_flip_page's re-allocation, flip_take) takes the pointer
 * drawn into it too: the promotion restores nothing there, no -EIO. */
static void lease_cursor_promoted_taken_page(void)
{
    cursor_shape();
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
    lease_mode(0x111,s,1);
    const struct fb_device *f=fbdev_get();
    flip_vram=calloc(1,(size_t)f->pitch*(f->height+32)); assert(flip_vram);
    flip_hw_cursor=false; acceleration=&flip_cursor_engine; reserve_hook=capture_reserve;
    flip_row_shown=flip_calls=0;
    fill_source(); assert(!present(0,0)); reference(NULL);
    assert(!strcmp(record.path,"flip") && flip_row_shown==480);
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,100,CIUKI_CURSOR_SET_SHOW) && lsc.sw && lsc.mono);
    assert(!present_damage(500,10,10,10) && flip_row_shown==0);
    assert(lsc.page[0].drawn && lsc.page[1].drawn);
    kmutex_lock(&presenter);
    int handle; gen_t generation; void *mapped;
    flip_take(&handle,&generation,&mapped);   /* the second page is gone */
    presenter_unlock();
    flip_release(handle,generation,mapped);
    printf("TRACE fx-hlmenu4 round 4 F5: after the take page1.drawn=%d\n",lsc.page[1].drawn);
    assert(!lsc.page[1].drawn);
    unsigned errors=lsc.stats.errors;
    flip_hw_cursor=true; hwc=(struct hw_cursor_model){0};
    assert(!fbdev_cursor_track(held.generation,110,60));
    assert(!lsc.sw && hwc.sets==1 && lsc.stats.promoted==1 && lsc.stats.errors==errors && !lsc.page[0].drawn);
    acceleration=NULL; unlease();
    free(flip_vram); flip_vram=0; reserve_hook=0; flip_hw_cursor=false;
    free(with_cursor); with_cursor=0; cursor_on=true;
    puts("PASS fx-hlmenu4 round 4 taken page: the flip's second page taken without a new one leaves no pointer to "
         "restore there; the promotion counts no -EIO");
}
#endif
static void lease_cursor_promoted(void)
{
    cursor_shape();
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
    /* 1. The pointer moves after the accelerator arrived: the motion-time
     *    tracker hands it to the hardware cursor, shape and position. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,50,CIUKI_CURSOR_SET_SHOW)); cursor_page_is(0,"promotion: software at the grant");
    assert(lsc.sw && lsc.mono && lsc.stats.draws==1);
    acceleration=&parked_hw; hwc=(struct hw_cursor_model){0};
    assert(!fbdev_cursor_track(held.generation,110,60));
    assert(!lsc.sw && lsc.hw_visible && hwc.sets==1 && hwc.shown && hwc.x==110 && hwc.y==60);
    assert(!memcmp(hwc.last.mask,cursor_mask,sizeof(cursor_mask)) && !memcmp(hwc.last.image,cursor_image,sizeof(cursor_image)) &&
           hwc.last.foreground_rgb==0xffffff && hwc.last.background_rgb==0 && hwc.last.exact_rgb);
    assert(lsc.stats.promoted==1 && lsc.stats.hw_shapes==1 && lsc.stats.hw_shows==1 && lsc.stats.hw_tracked==1 && lsc.stats.tracked==0);
    cursor_on=false; cursor_page_is(0,"promotion: the software pixels left the page");
    /* Frames over the pointer no longer remove and redraw anything. */
    unsigned draws=lsc.stats.draws, restores=lsc.stats.restores, excludes=lsc.stats.excludes;
    for (unsigned i=0;i<8;i++) assert(!present_damage(96,46,48,48));
    assert(lsc.stats.draws==draws && lsc.stats.restores==restores && lsc.stats.excludes==excludes);
    cursor_page_is(0,"promotion: frames under the hardware cursor");
    lease_cursor_hw_record[0]=0;
    acceleration=NULL; unlease();
    assert(strstr(lease_cursor_hw_record,"final=hw") && strstr(lease_cursor_hw_record,"promoted=1"));
    cursor_on=true;

    /* 2. A pointer loaded hidden: the next request (SHOW) finds it promoted
     *    and the hardware cursor shows it. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,50,0) && lsc.sw && !lsc.visible);
    acceleration=&parked_hw; hwc=(struct hw_cursor_model){0};
    struct ciuki_accel_request show={.size=sizeof(show),.operation=CIUKI_ACCEL_CURSOR_SHOW,.generation=held.generation,.colour=1};
    assert(!fbdev_accel_request(&show) && !lsc.sw && hwc.sets==1 && hwc.shown && lsc.stats.promoted==1 && lsc.stats.draws==0);
    acceleration=NULL; unlease();

    /* 3. A page flip is the third point (a program that presents while the
     *    pointer rests): covered by lsc_page_ready's call; here the plain
     *    frame path keeps a resting software pointer exact until then. */
    /* 4. A colour pointer stays in software: the hardware cursor has two colours. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    static uint32_t argb[32*32];
    for (unsigned i=0;i<32*32;i++) argb[i]=0xff000000u|(i*2654435761u>>8);
    assert(!fbdev_cursor_argb(held.generation,100,50,32,32,true,argb) && lsc.sw && !lsc.mono);
    acceleration=&parked_hw; hwc=(struct hw_cursor_model){0};
    assert(!fbdev_cursor_track(held.generation,110,60) && lsc.sw && !hwc.sets && !lsc.stats.promoted && lsc.stats.tracked==1);
    acceleration=NULL; unlease();

    /* 5. A hardware cursor that refuses the shape leaves the software pointer
     *    in place, asked once. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,50,CIUKI_CURSOR_SET_SHOW)); cursor_page_is(0,"refusal: software at the grant");
    acceleration=&refusing_hw; hwc=(struct hw_cursor_model){0};
    assert(!fbdev_cursor_track(held.generation,110,60) && lsc.sw && !lsc.mono && !hwc.shown && !lsc.stats.promoted && lsc.stats.tracked==1);
    cursor_x=110; cursor_y=60; cursor_page_is(0,"refusal: the software pointer moved");
    assert(!fbdev_cursor_track(held.generation,120,70) && lsc.sw && lsc.stats.tracked==2);
    acceleration=NULL; unlease();

    /* 6. Round 2: the shape the hardware cursor already holds is not hidden,
     *    loaded and shown again (the desktop names the same arrow again when
     *    another window of the program becomes the cursor's source). A new
     *    shape, new colours and a new lease are loaded. */
    lease_mode(0x111,s,1);
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=&parked_hw; hwc=(struct hw_cursor_model){0};
    struct ciuki_accel_request same=mono_set(40,30);
    assert(!fbdev_accel_request(&same) && hwc.sets==1 && hwc.shown && hwc.x==40);
    unsigned hides=hwc.hides, shows=hwc.shows;
    same=mono_set(44,33);
    assert(!fbdev_accel_request(&same) && hwc.sets==1 && hwc.hides==hides && hwc.shown && hwc.x==44 && hwc.y==33);
    assert(hwc.shows==shows+1);   /* the model counts the (idempotent) show request; no hide came before it */
    same=mono_set(44,33); same.rect.width=0;   /* the same shape, loaded hidden */
    assert(!fbdev_accel_request(&same) && hwc.sets==1 && !hwc.shown);
    same=mono_set(50,35);
    assert(!fbdev_accel_request(&same) && hwc.sets==1 && hwc.shown && hwc.x==50);
    same.cursor_image[3]^=0x00ff0000u;   /* another shape */
    assert(!fbdev_accel_request(&same) && hwc.sets==2 && hwc.shown);
    same.colour=0x00ff00;                /* other colours */
    assert(!fbdev_accel_request(&same) && hwc.sets==3 && hwc.shown);
    assert(lsc.stats.hw_same==3 && lsc.stats.hw_shapes==6);
    lease_cursor_hw_record[0]=0;
    acceleration=NULL; unlease();
    assert(strstr(lease_cursor_hw_record,"same=3"));
    lease_mode(0x111,s,1);               /* a new mode set: the chip's cursor memory is not trusted */
    fill_source(); assert(!present(0,0)); reference(NULL);
    acceleration=&parked_hw;
    assert(!fbdev_accel_request(&same) && hwc.sets==4 && hwc.shown);
    acceleration=NULL; unlease();
    free(with_cursor); with_cursor=0;
    puts("PASS fx-hltrain round 2 hardware cursor: a request for the shape already loaded neither hides nor reloads it; "
         "a new shape, new colours and a new mode load it");
    puts("PASS fx-hltrain lease pointer: a two-colour software pointer set before the leased mode's accelerator was ready "
         "goes to the hardware cursor at the next motion or request (shape, colours, position, visibility), frames no longer "
         "remove and redraw it, a colour pointer and a refused shape stay in software");
}
#endif
#ifndef FLIP_VBE_FIXTURE
/* --- fx-legacydrm round 6 (lead decision R5-6; docs/design/mesa-drm-port.md
 * L.12.1): a DRI1 module's page flip (Rage 128 r128_cce_dispatch_flip,
 * Radeon radeon_cp_dispatch_flip) shows one of its client's private planes,
 * at a byte offset that is not a row of the visible page. The family tells
 * fbdev (fbdev_render3d_scanout) inside its 3D section; screen captures and
 * the lease's software pointer follow the plane the CRTC shows, the pointer
 * only once the flip ran (settled), and the plane the CRTC leaves is the
 * client's again (its save-under dropped, never written back). */
static void plane_is(const uint8_t *page, const uint8_t *frame, bool pointer, const char *what)
{
    const struct fb_device *f=fbdev_get();
    uint8_t *saved=expected; bool on=cursor_on;
    expected=(uint8_t *)frame; cursor_on=pointer;
    cursor_reference();
    expected=saved; cursor_on=on;
    for (unsigned y=0;y<f->height;y++)
        for (unsigned x=0;x<f->width*(f->bpp/8);x++)
            if ((page[(size_t)y*f->pitch+x]^with_cursor[(size_t)y*f->pitch+x])&~reserved_bits(f,x)) {
                printf("FAIL fx-legacydrm %s: row %u byte %u got %02x expected %02x (pointer %s at %d,%d)\n",what,y,x,
                       page[(size_t)y*f->pitch+x],with_cursor[(size_t)y*f->pitch+x],pointer ? "on" : "off",cursor_x,cursor_y);
                exit(1);
            }
}
static void capture_is(const uint8_t *frame, const char *what)
{
    const struct fb_device *f=fbdev_get();
    unsigned bytes=f->width*(f->bpp/8);
    uint8_t *got=malloc((size_t)f->width*f->height*4); assert(got);
    assert(!fbdev_capture_rows(f->generation,0,f->height,got,f->width*f->height*4));
    for (unsigned y=0;y<f->height;y++)
        if (memcmp(got+(size_t)y*bytes,frame+(size_t)y*f->pitch,bytes)) {
            printf("FAIL fx-legacydrm %s: capture row %u\n",what,y); exit(1);
        }
    free(got);
}
static void module_flip(void)
{
    cursor_shape();
    struct ciuki_present_surface s={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565};
    lease_mode(0x111,s,1);
    const struct fb_device *f=fbdev_get();
    size_t plane=(size_t)f->pitch*f->height;
    flip_vram_bytes=2*plane+(size_t)f->pitch*32;
    flip_vram=calloc(1,flip_vram_bytes); assert(flip_vram);
    acceleration=&parked_sw; reserve_hook=capture_reserve;
    fill_source(); assert(!present(0,0)); reference(NULL);
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SET,0xffffff,100,50,CIUKI_CURSOR_SET_SHOW));
    cursor_page_is(0,"module: row 0 before the first flip");
    /* The client's two planes, page-aligned past the visible frame (not on
     * a row boundary), each holding one rendered frame. */
    uint32_t a=(uint32_t)plane+4096u, b=a+(uint32_t)plane+8192u;
    uint8_t *pa=flip_vram+4096, *pb=flip_vram+plane+12288;
    uint8_t *fa=malloc(plane), *fb=malloc(plane); assert(fa && fb);
    for (size_t i=0;i<plane;i++) { fa[i]=(uint8_t)rnd(); fb[i]=(uint8_t)rnd(); }
    memcpy(pa,fa,plane); memcpy(pb,fb,plane);
    unsigned syncs=parked_syncs, errors=lsc.stats.errors;

    /* 1. A FLIP queued to plane A: the pointer is owed there, not drawn while
     *    the engine may still render A; the capture refuses, and a move is
     *    answered without pixels. */
    assert(!fbdev_render3d_enter(held.generation));
    syncs=parked_syncs;   /* the section's own entry synchronised the 2D engine */
    fbdev_render3d_scanout(a,false);
    assert(lsc_shown()==2 && fbdev_render3d_pointer_owed());
    fbdev_render3d_park_screen(true); fbdev_render3d_park();
    plane_is(pa,fa,false,"queued flip: no pointer on the plane the engine may still draw");
    cursor_page_is(0,"queued flip: row 0 keeps its pointer and save-under");
    uint8_t *got=malloc((size_t)f->width*f->height*4); assert(got);
    assert(fbdev_capture_rows(f->generation,0,f->height,got,f->width*f->height*4)==-EIO);
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,120,70,0));
    plane_is(pa,fa,false,"queued flip: a move waits");

    /* 2. Settled (the family waited for the flip's frame): the park draws
     *    the pointer on A where it is now; captures read A without it; moves
     *    go through the borrowed claim, no engine synchronisation. */
    assert(!fbdev_render3d_resume(held.generation));
    fbdev_render3d_scanout(a,true);
    assert(!fbdev_render3d_pointer_owed());
    fbdev_render3d_park_screen(true); fbdev_render3d_park();
    plane_is(pa,fa,true,"settled flip: pointer on the shown plane");
    capture_is(fa,"settled flip: the shown plane, pointer excluded");
    assert(!cursor_call(CIUKI_ACCEL_CURSOR_MOVE,0,300,200,0));
    plane_is(pa,fa,true,"settled flip: moved on the shown plane");
    assert(!fbdev_cursor_track(held.generation,310,210)); cursor_x=310; cursor_y=210;
    plane_is(pa,fa,true,"settled flip: tracked on the shown plane");

    /* 3. The next flip to B: A becomes the client's back buffer (its
     *    save-under dropped: the pointer's pixels stay until the client's
     *    next frame there); B gets the pointer once its flip ran. */
    assert(!fbdev_render3d_resume(held.generation));
    fbdev_render3d_scanout(b,false);
    assert(fbdev_render3d_pointer_owed() && !lsc.page[2].drawn);
    fbdev_render3d_park_screen(true); fbdev_render3d_park();
    plane_is(pb,fb,false,"second flip queued: B untouched");
    plane_is(pa,fa,true,"second flip queued: A left as it was (never restored over the client's drawing)");
    assert(!fbdev_render3d_resume(held.generation));
    memcpy(pa,fa,plane);   /* the client's next frame into A */
    fbdev_render3d_scanout(b,true);
    fbdev_render3d_park_screen(true); fbdev_render3d_park();
    plane_is(pb,fb,true,"second flip settled: pointer on B");
    plane_is(pa,fa,false,"second flip settled: A is the client's");
    capture_is(fb,"second flip settled: capture of B");

    /* 4. The module's cleanup (close): row 0 shows again, with the pointer
     *    where it is now once the claim is released; B is the client's. */
    assert(!fbdev_render3d_resume(held.generation));
    fbdev_render3d_scanout(0,true);
    assert(lsc_shown()==0 && !lsc.page[2].drawn && !fbdev_render3d_pointer_owed());
    fbdev_render3d_leave();
    cursor_page_is(0,"cleanup: row 0 with the pointer at its current position");
    capture_is(expected,"cleanup: capture of row 0");
    assert(parked_syncs>=syncs && lsc.stats.errors==errors && !lsc.stats.busy);

    /* 5. The panic path homes the module's page without a lock. */
    assert(!fbdev_render3d_enter(held.generation));
    fbdev_render3d_scanout(a,true);
    assert(module_page_live());
    fbdev_panic_scanout_home();
    assert(!module_page_live() && lsc_shown()==0);
    fbdev_render3d_leave();
    /* 6. Another accelerator (or a new generation) is never followed. */
    assert(!fbdev_render3d_enter(held.generation));
    fbdev_render3d_scanout(a,true);
    assert(module_page_live());
    fbdev_render3d_scanout(0,true);
    fbdev_render3d_leave();
    assert(!module_page_live());

    assert(!cursor_call(CIUKI_ACCEL_CURSOR_SHOW,0,0,0,0)); cursor_page_is(0,"module: hidden");
    acceleration=NULL; unlease();
    free(got); free(fa); free(fb); free(flip_vram); flip_vram=0; flip_vram_bytes=0; reserve_hook=0;
    free(with_cursor); with_cursor=0;
    puts("PASS fx-legacydrm round 6 (R5-6) module page flip: captures and the lease's software pointer follow the "
         "client plane the CRTC shows (byte offset), the pointer only once the flip ran, the plane left behind "
         "is the client's (save-under dropped, never written back), row 0 again at the cleanup, panic home");
}
#endif
#ifdef FLIP_VBE_FIXTURE
/* fx-scperf: T23 trial upd12q, StarCraft's 640x480x8 lease on the mode the
 * native Savage driver set ("mode_path ... path=native-driver"): no
 * accelerator at 8 bpp, and the VBE display start refused every call
 * because the VESA driver's screen was not active. The first frame went
 * into a second page that was never shown. On a native provider's mode the
 * lease now goes direct from its first frame; on a mode the BIOS set the
 * VBE flip is unchanged. */
static void native_mode_direct(void)
{
    reserve_hook=alias_reserve; replace_hook=alias_replace;
    lease_extra=0x105;
    lease_mode(0x105,(struct ciuki_present_surface){640,480,640,640*480,CIUKI_PRESENT_INDEX8},1);
    const struct fb_device *f=fbdev_get();
    static const struct display_mode_provider native={0};
    present_provider=&native;
    flip_row_shown=flip_calls=0;
    for (unsigned i=0;i<3;i++) {
        fill_source(); assert(!present(0,0));
        assert(!strcmp(record.path,"direct") && !flip_calls && !lease_flip.row && !flip_refused);
        for (unsigned y=0;y<480;y++) assert(!memcmp(f->mapped+(size_t)y*f->pitch,user_frame+(size_t)y*640,640));
    }
    present_provider=0; /* the BIOS's mode: the VBE flip as before */
    fill_source(); assert(!present(0,0));
    assert(!strcmp(record.path,"flip") && flip_calls==1 && flip_row_shown==480);
    unlease(); lease_extra=0;
    puts("PASS fx-scperf native-driver 8-bpp lease: direct from the first frame, no VBE display start attempted; "
         "a BIOS mode still flips through VBE 4F07h");
}
#endif
/* fx-scperf round 2: the lease's frame cadence (trial upd12r: the lead
 * needs the game's frame intervals, min/avg/max and the share over 20 ms,
 * and whether FRAME calls slept in the presenter's pacing wait). Frames at
 * known ticks (no TSC in this fixture: intervals in whole milliseconds). */
static int frame_at(uint64_t tick)
{
    g_ticks=tick;
    struct ciuki_w32_display_args q={.action=W32_DISPLAY_FRAME,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=USER_BASE};
    w32_display_call(&game_thread,&q);
    assert(!pins_live && !pages_out && !game_thread.cleanup);
    return (int)q.error;
}
static void cadence_record_test(void)
{
    lease_extra=0x105;
    lease_mode(0x105,(struct ciuki_present_surface){640,480,640,640*480,CIUKI_PRESENT_INDEX8},1);
    fill_source();
    present_wait=true; present_step=0; present_cadence_record[0]=0;
    const uint64_t base=100000; /* a whole second: the 60 Hz grid starts here */
    assert(!frame_at(base) && record.frames==1 && !present_cadence_record[0]); /* at=first: no cadence */
    unsigned sleeps=present_sleeps;
    assert(!frame_at(base+17) && !frame_at(base+34) && !frame_at(base+51));
    assert(!frame_at(base+81) && !frame_at(base+141));
    assert(present_sleeps==sleeps); /* every one past its slot: no pacing sleep */
    /* Called again in the same tick: sleeps to the next slot (150 ms). */
    assert(!frame_at(base+141) && g_ticks==base+150 && present_sleeps==sleeps+9);
    /* Refused while another frame is in flight. */
    frame_running=true;
    assert(frame_at(base+160));
    frame_running=false;
    assert(!present_cadence_record[0]);
    /* 2 s after the first record: the periodic one with this window. */
    assert(!frame_at(base+2041));
    printf("TRACE fx-scperf %s\n",present_cadence_record);
    assert(!strcmp(present_cadence_record,"[display] present-cadence at=periodic gaps=7 min_us=9000 "
                   "avg_us=291571 max_us=1891000 over20=3 hist=4/0/1/0/2 paced=1 paced_max_ms=9 busy=1"));
    /* The next window starts at that frame. */
    present_cadence_record[0]=0;
    assert(!frame_at(base+4041));
    assert(!strcmp(present_cadence_record,"[display] present-cadence at=periodic gaps=1 min_us=2000000 "
                   "avg_us=2000000 max_us=2000000 over20=1 hist=0/0/0/0/1 paced=0 paced_max_ms=0 busy=0"));
    present_wait=false;
    unlease(); lease_extra=0;
    puts("PASS fx-scperf present-cadence record: frame intervals min/avg/max, over 20 ms, histogram, "
         "paced sleeps and busy refusals per record window");
}
/* fx-wormsflick (trial upd12t boot 81): Worms Armageddon's intro on the T23
 * Savage, 640x480x8 lease set by the native driver (path=direct). Every
 * frame DXMfc's CDxPalette::StepFade sets the screen palette
 * (SetEntries(0, 256) + SetPalette: two PALETTE-worthy changes), draws, and
 * flips. The modelled provider has the Savage's retrace wait: the panel
 * starts a retrace every RETRACE_MS (17: 58.8 Hz, so the retrace drifts
 * through every phase of the 60 Hz slot grid) and a DAC load costs
 * LOAD_MS (the load plus the copy of the T23, ~2-3 ms). The provider sees
 * the screen's row 0 at each load: the previous frame must still be there
 * (the load precedes the copy) and the entries must be the frame's own. */
#define RETRACE_MS 17u
#define LOAD_MS 2u
static uint64_t retrace_phase=5, last_retrace;
static unsigned retrace_waits, dac_retrace_loads, dac_plain_loads;
static int retrace_error;
static uint8_t load_screen0;
static uint32_t load_entry0;
static bool load_at_retrace;
static uint64_t load_done; /* g_ticks after the last DAC load */
/* fx-wormsflick round 2: what another thread does while a loader waits for
 * the retrace (vblank_hook, run once inside the provider's wait) or loads
 * (load_hook, once, inside the load); a failing load (load_error); loads
 * made while no lease was active (stale_loads); the last load's range. */
static void (*vblank_hook)(void), (*load_hook)(void);
static int load_error;
static unsigned stale_loads, load_first, load_count;
static int fixture_vblank(void)
{
    retrace_waits++;
    if (vblank_hook) { void (*h)(void)=vblank_hook; vblank_hook=0; h(); }
    if (retrace_error) return retrace_error;
    uint64_t next=g_ticks<retrace_phase ? retrace_phase :
        retrace_phase+((g_ticks-retrace_phase)/RETRACE_MS+1u)*RETRACE_MS;
    g_ticks=next; last_retrace=next;
    return 0;
}
static int fixture_lease_palette(unsigned first, unsigned count, const uint8_t *bgr0)
{
    assert(bgr0 && first<256 && count && count<=256-first);
    load_at_retrace=g_ticks==last_retrace;
    if (load_at_retrace) dac_retrace_loads++; else dac_plain_loads++;
    load_screen0=fbdev_get()->mapped[0];
    if (!first) load_entry0=(uint32_t)bgr0[2]<<16|(uint32_t)bgr0[1]<<8|bgr0[0];
    if (!active) stale_loads++;
    load_first=first; load_count=count;
    g_ticks+=LOAD_MS;
    load_done=g_ticks;
    if (load_hook) { void (*h)(void)=load_hook; load_hook=0; h(); }
    return load_error;
}
static const struct display_mode_provider retrace_provider={.indexed_dac_bits=8,.lease_palette=fixture_lease_palette,
    .lease_vblank=fixture_vblank};
static uint32_t step_colour(unsigned n) { return (n*0x030507u)&0xffffffu; }
/* SetEntries(0, 256) of step N (entry 0 carries N's colour). */
static uint32_t set_entries(unsigned n)
{
    uint32_t v=step_colour(n);
    for (unsigned i=0;i<256;i++) memcpy(user+i*4,&v,4);
    struct ciuki_w32_display_args q={.action=W32_DISPLAY_PALETTE,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=0,.first=0,.count=256};
    w32_display_call(&game_thread,&q);
    assert(!q.error && q.result==W32_DISPLAY_PALETTE_SHOWN && !game_thread.cleanup);
    return q.result;
}
static uint32_t flip_frame(uint8_t content, uint32_t *error)
{
    memset(user_frame,content,640*480);
    struct ciuki_w32_display_args q={.action=W32_DISPLAY_FRAME,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=USER_BASE};
    w32_display_call(&game_thread,&q);
    assert(!pins_live && !pages_out && !game_thread.cleanup && !frame_running);
    *error=q.error;
    return q.result;
}
static void wormsflick_frames(void)
{
    lease_extra=0x105;
    lease_mode(0x105,(struct ciuki_present_surface){640,480,640,640*480,CIUKI_PRESENT_INDEX8},1);
    const struct fb_device *f=fbdev_get();
    present_provider=&retrace_provider;
    present_wait=true; present_step=0; present_palette_record[0]=0;
    retrace_waits=dac_retrace_loads=dac_plain_loads=0; retrace_error=0;
    g_ticks=300000; retrace_phase=300005;
    uint32_t error;
    /* No frame yet: the logo's palette loads at once, at the retrace (the
     * first wait also measures the refresh: two retrace starts). */
    set_entries(0);
    assert(retrace_waits==2 && dac_retrace_loads==1 && !dac_plain_loads && load_entry0==step_colour(0));
    assert(vblank_period_us==RETRACE_MS*1000u && record.palette.alone==1 && record.palette.retrace==1);
    assert(flip_frame(0,&error)==1 && !error && f->mapped[0]==0); /* nothing pending: no wait */
    /* The fade: per frame StepFade (two sets), draw, Flip. */
    uint64_t starts[64], skew_max=0; unsigned waits_before=retrace_waits;
    for (unsigned n=1;n<=60;n++) {
        g_ticks+=4; /* the game draws (DXMfc) */
        unsigned loads=dac_retrace_loads+dac_plain_loads;
        set_entries(n); set_entries(n); /* SetEntries(0, 256), then SetPalette */
        assert(dac_retrace_loads+dac_plain_loads==loads); /* left to the frame they belong to */
        assert(f->mapped[0]==(uint8_t)(n-1));
        assert(flip_frame((uint8_t)n,&error)==W32_DISPLAY_FRAME_RETRACE && !error);
        /* One load, at the retrace, before the copy, with this frame's entries. */
        assert(dac_retrace_loads+dac_plain_loads==loads+1 && load_at_retrace);
        assert(load_screen0==(uint8_t)(n-1) && load_entry0==step_colour(n) && f->mapped[0]==(uint8_t)n);
        /* The new colours over the previous frame: from the load's end to
         * the copy's (the copy itself takes no fixture time). */
        if (g_ticks-load_done>skew_max) skew_max=g_ticks-load_done;
        starts[n]=last_retrace;
    }
    /* One frame per refresh: the retrace never costs the next slot. */
    unsigned longest=0;
    for (unsigned n=2;n<=60;n++) if (starts[n]-starts[n-1]>longest) longest=(unsigned)(starts[n]-starts[n-1]);
    assert(longest==RETRACE_MS && retrace_waits==waits_before+60 && !dac_plain_loads && !skew_max);
    printf("TRACE fx-wormsflick fade of 60 steps: 60 frames on 60 consecutive retraces (longest interval %u ms, "
           "panel %u ms, 60 Hz slots), each DAC load at the retrace right before its frame's copy (skew %u ms) with "
           "its own entries\n",longest,RETRACE_MS,(unsigned)skew_max);
    /* A frame without a palette change goes at once (no wait). */
    waits_before=retrace_waits; g_ticks+=4;
    assert(flip_frame(99,&error)==1 && !error && retrace_waits==waits_before && f->mapped[0]==99);
    /* Entries no frame takes: the display worker loads them alone after
     * DAC_DEFER_MS, at the retrace. */
    g_ticks+=4; set_entries(100);
    unsigned loads=dac_retrace_loads; display_present_poll();
    assert(dac_retrace_loads==loads); /* not yet */
    g_ticks+=DAC_DEFER_MS; display_present_poll();
    assert(dac_retrace_loads==loads+1 && load_entry0==step_colour(100) && !dac_deferred && record.palette.fallback==1);
    /* Frames stopped: SetEntries loads at once (at the retrace). */
    g_ticks+=DAC_FLOW_MS+1; loads=dac_retrace_loads;
    set_entries(101); assert(dac_retrace_loads==loads+1 && load_entry0==step_colour(101));
    /* A failed retrace wait: the load and the frame still go, one after the
     * other, as before; the frame is no retrace frame. */
    g_ticks+=1; flip_frame(101,&error); g_ticks+=4; set_entries(102); retrace_error=-ETIMEDOUT;
    unsigned plain=dac_plain_loads;
    assert(flip_frame(102,&error)==1 && !error && dac_plain_loads==plain+1 && load_entry0==step_colour(102) &&
           load_screen0==101 && f->mapped[0]==102 && record.palette.retrace_errors==1);
    retrace_error=0;
    /* The record of the window (the next periodic present closes it). */
    g_ticks+=2100; assert(flip_frame(103,&error)==1 && !error);
    printf("TRACE fx-wormsflick %s\n",present_palette_record);
    assert(strstr(present_palette_record,"[display] present-palette at=periodic with_frame="));
    assert(strstr(present_palette_record," retrace_err=1 ") && strstr(present_palette_record," fallback=1 ") &&
           strstr(present_palette_record," period_us=17000"));
    present_wait=false; present_provider=0;
    unlease(); lease_extra=0;
    puts("PASS fx-wormsflick palette with its frame: PALETTE while frames flow waits for the next FRAME, which loads the DAC "
         "at the lease CRTC's retrace and copies at once (W32_DISPLAY_FRAME_RETRACE, one frame per refresh, the next slot "
         "from the frame's own); alone at the retrace when no frame flows or none takes the entries; a failed wait still loads");
}
/* fx-wormsflick round 2 (Codex design-conformance review of round 1,
 * build/codex/review-wormsflick-1.md): the DAC loader against the lease's
 * life and the frames. One thread runs here: what another thread does
 * while a loader waits for the retrace or loads is run from inside the
 * provider's wait (vblank_hook) or load (load_hook). */
static struct ciuki_w32_display_args palette_call(struct proc_thread *t, unsigned first, unsigned count, uint32_t colour)
{
    for (unsigned i=0;i<count;i++) memcpy(user+i*4,&colour,4);
    struct ciuki_w32_display_args q={.action=W32_DISPLAY_PALETTE,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=0,.first=first,.count=count};
    w32_display_call(t,&q);
    assert(!t->cleanup);
    return q;
}
static unsigned dac_attempts(void) { return dac_retrace_loads+dac_plain_loads; }
/* A retrace-capable 640x480x8 lease whose frames flow (one shown). */
static void r2_lease(uint64_t at)
{
    lease_extra=0x105;
    lease_mode(0x105,(struct ciuki_present_surface){640,480,640,640*480,CIUKI_PRESENT_INDEX8},1);
    present_provider=&retrace_provider;
    present_wait=true; present_step=0; probe_sleep=0;
    retrace_waits=dac_retrace_loads=dac_plain_loads=0; retrace_error=0; load_error=0; stale_loads=0;
    vblank_hook=load_hook=0;
    g_ticks=at; retrace_phase=at+5;
    set_entries(0); /* the first load also measures the refresh */
    uint32_t error;
    assert(flip_frame(0,&error)==1 && !error && fbdev_get()->mapped[0]==0);
}
static void r2_unlease(void)
{
    present_provider=0; /* the fixture provider has no end(): the BIOS's return */
    unlease();
    present_wait=false; lease_extra=0;
}
/* Another thread: the desktop revokes the lease (as the display worker for
 * a faulted holder, or Ctrl+Alt+Del). */
static void hook_revoke(void)
{
    present_provider=0;
    struct ciuki_w32_display_args a=held; a.action=W32_DISPLAY_REVOKE;
    assert(!w32_display_call(&desk_thread,&a) && !a.error && !display_present_active());
}
/* ... then grants the mode again to the program, which sets 16 entries of
 * the new lease (loaded at once: no frame of that lease yet). */
static uint32_t regrant_colour;
static void hook_regrant(void)
{
    hook_revoke();
    held=(struct ciuki_w32_display_args){.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=0x105,.scale=1,
        .surface={640,480,640,640*480,CIUKI_PRESENT_INDEX8}};
    display_frame_complete(fbdev_get()->generation,true); /* the desktop repainted */
    w32_display_call(&desk_thread,&held);
    assert(!held.error && held.result);
    present_provider=&retrace_provider;
    struct ciuki_w32_display_args q=palette_call(&second_thread,0,16,regrant_colour);
    assert(!q.error && q.result==W32_DISPLAY_PALETTE_SHOWN);
}
/* The program's next frame (another of its threads, or the pacing worker). */
static struct ciuki_w32_display_args hooked_frame;
static uint8_t hooked_content;
static void hook_frame(void)
{
    memset(user_frame,hooked_content,640*480);
    hooked_frame=(struct ciuki_w32_display_args){.action=W32_DISPLAY_FRAME,.pid=other.pid,.token=held.token,
        .generation=held.generation,.address=USER_BASE};
    w32_display_call(&game_thread,&hooked_frame);
    assert(!pins_live && !frame_running && !game_thread.cleanup);
}
/* SetEntries of another thread while a load runs (merged, no load). */
static void hook_nested_entries(void)
{
    struct ciuki_w32_display_args q=palette_call(&second_thread,200,2,0x445566);
    assert(!q.error && q.result==W32_DISPLAY_PALETTE_SHOWN);
}
/* The other thread's loader ends after three ticks of the frame's hold. */
static unsigned probe_ticks;
static void finish_other_loader(void) { if (++probe_ticks==3) dac_loading=false; }
static void round2_finding1(void)
{
    /* 1a. Review finding 1: a revoke while a standalone load waits for the
     * retrace. The loader proves the lease after the wait and loads
     * nothing; the revoke waited for it (bounded: here the loader is the
     * revoke's own caller, so the bound runs out and is recorded). */
    r2_lease(500000);
    g_ticks+=DAC_FLOW_MS+1; /* frames stopped: SetEntries loads at once, at the retrace */
    unsigned attempts=dac_attempts(), vbe=dac_calls;
    revoke_loader_record[0]=0; vblank_hook=hook_revoke;
    struct ciuki_w32_display_args q=palette_call(&game_thread,0,256,step_colour(7));
    assert(!q.error && !vblank_hook);
    if (dac_attempts()!=attempts || dac_calls!=vbe || stale_loads) {
        printf("FAIL fx-wormsflick round 2: a load for a revoked lease (fixture %u, vbe %u, stale %u)\n",
               dac_attempts()-attempts,dac_calls-vbe,stale_loads);
        exit(1);
    }
    assert(!dac_loading && !active && !display_present_active());
    assert(strstr(revoke_loader_record,"[display] present_lease=revoke-loader token=") &&
           strstr(revoke_loader_record," waited_ms=100"));
    present_wait=false; lease_extra=0;
    /* 1b. A revoke and a new grant while the old lease's loader waits; the
     * new lease's program sets 16 entries and they load. The old loader
     * (256 entries pending) must neither load into the new lease nor have
     * its bytes rewritten by the new one: it cancels, and touches none of
     * the new lease's loader state. */
    r2_lease(600000);
    g_ticks+=DAC_FLOW_MS+1;
    uint32_t old_token=held.token;
    regrant_colour=0x123456; vblank_hook=hook_regrant; attempts=dac_attempts();
    q=(struct ciuki_w32_display_args){0};
    for (unsigned i=0;i<256;i++) { uint32_t v=step_colour(8); memcpy(user+i*4,&v,4); }
    q=(struct ciuki_w32_display_args){.action=W32_DISPLAY_PALETTE,.pid=other.pid,.token=old_token,
        .generation=held.generation,.address=0,.first=0,.count=256};
    w32_display_call(&game_thread,&q);
    assert(!q.error && held.token!=old_token && active && token==held.token);
    if (dac_attempts()!=attempts+1 || load_first || load_count!=16 || load_entry0!=0x123456 || stale_loads) {
        printf("FAIL fx-wormsflick round 2: the old lease's loader loaded into the new lease (%u loads, last %u+%u entry0 %06x)\n",
               dac_attempts()-attempts,load_first,load_count,load_entry0);
        exit(1);
    }
    assert(!dac_loading && dac_dirty_first==256 && !dac_dirty_end && vblank_period_us==RETRACE_MS*1000u);
    r2_unlease();
    puts("PASS fx-wormsflick round 2 loader against the lease: a revoke during the retrace wait cancels the load (the revoke "
         "waits for the loader, bounded and recorded), a new grant during it leaves the old loader nothing to load or own");
}
static void round2_finding2(void)
{
    const struct fb_device *f=fbdev_get();
    uint32_t error;
    /* 2a. Review finding 2: the display worker's standalone load (entries
     * no frame took) waits for the retrace; the program's next frame
     * arrives meanwhile. It is held behind the load (here, one thread, the
     * hold runs out: refused busy, DDERR_WASSTILLDRAWING) and never shows
     * its pixels with the old entries; the load goes over the previous
     * frame, the retried frame follows it. */
    r2_lease(700000);
    g_ticks+=4; set_entries(20); /* deferred: frames flow */
    g_ticks+=DAC_DEFER_MS;
    hooked_content=21; hooked_frame=(struct ciuki_w32_display_args){0}; vblank_hook=hook_frame;
    unsigned at_retrace=dac_retrace_loads;
    display_present_poll();
    if (hooked_frame.error!=EBUSY || f->mapped[0]!=0 || load_screen0!=0) {
        printf("FAIL fx-wormsflick round 2: a frame overtook the standalone load (frame error %u, screen %u at the load)\n",
               hooked_frame.error,load_screen0);
        exit(1);
    }
    assert(!hooked_frame.result && dac_retrace_loads==at_retrace+1 && load_entry0==step_colour(20));
    assert(record.palette.frame_busy==1 && record.palette.fallback==1 && record.cadence.busy>=1);
    g_ticks+=4; assert(flip_frame(21,&error)==1 && !error && f->mapped[0]==21);
    /* 2b. The same hold when the other loader ends within the bound: the
     * frame waits (three ticks), then copies. */
    g_ticks+=20;
    dac_loading=true; probe_ticks=0; probe_sleep=finish_other_loader;
    unsigned waits=record.palette.frame_waits;
    assert(flip_frame(22,&error)==1 && !error && f->mapped[0]==22);
    probe_sleep=0;
    if (probe_ticks!=3 || record.palette.frame_waits!=waits+1 || record.palette.frame_wait_max_us<3000) {
        printf("FAIL fx-wormsflick round 2: the frame did not wait for the loader in flight (%u ticks)\n",probe_ticks);
        exit(1);
    }
    r2_unlease();
    puts("PASS fx-wormsflick round 2 frame admission: a frame never overtakes a standalone DAC load in flight; it waits "
         "outside the locks (at most 50 ms, then busy) and copies after the load");
}
static void round2_finding4(void)
{
    const struct fb_device *f=fbdev_get();
    uint32_t error;
    unsigned attempts;
    struct ciuki_w32_display_args q;
    /* 4a. Review finding 4: the frame's own load fails. The frame still
     * goes, without the retrace answer; its entries stay dirty and the
     * next frame loads them at its retrace. */
    r2_lease(800000);
    g_ticks+=4; set_entries(30); set_entries(30);
    load_error=-EIO; unsigned errors=record.palette.load_errors;
    uint32_t r=flip_frame(30,&error);
    if (r!=1 || dac_dirty_first || dac_dirty_end!=256 || !dac_deferred) {
        printf("FAIL fx-wormsflick round 2: failed load answered %u, entries %u-%u kept=%d\n",r,dac_dirty_first,
               dac_dirty_end,(int)dac_deferred);
        exit(1);
    }
    assert(!error && f->mapped[0]==30 && !dac_loading && record.palette.load_errors==errors+1);
    load_error=0; g_ticks+=4;
    assert(flip_frame(31,&error)==W32_DISPLAY_FRAME_RETRACE && !error && load_at_retrace && load_entry0==step_colour(30));
    assert(dac_dirty_first==256 && !dac_dirty_end && !dac_deferred);
    /* 4b. A standalone load fails while another thread adds entries: no
     * second pass; the failed and the new entries stay dirty together, and
     * the display worker retries them DAC_DEFER_MS later. */
    g_ticks+=DAC_FLOW_MS+1;
    load_error=-EIO; load_hook=hook_nested_entries; attempts=dac_attempts();
    q=palette_call(&game_thread,0,16,0x0a0b0c);
    assert(!q.error && !load_hook);
    if (dac_attempts()!=attempts+1 || dac_dirty_first || dac_dirty_end!=202 || !dac_deferred) {
        printf("FAIL fx-wormsflick round 2: draining went on after a failed load (%u loads, entries %u-%u)\n",
               dac_attempts()-attempts,dac_dirty_first,dac_dirty_end);
        exit(1);
    }
    load_error=0;
    display_present_poll(); assert(dac_attempts()==attempts+1); /* not yet */
    g_ticks+=DAC_DEFER_MS; display_present_poll();
    assert(dac_attempts()==attempts+2 && !load_first && load_count==202 && dac_dirty_first==256 && !dac_deferred);
    /* 4c. A load that keeps failing: frames retry it DAC_FAIL_MAX times,
     * then the entries wait for the next PALETTE (the fallback too). */
    g_ticks+=4; assert(flip_frame(39,&error)==1 && !error); /* frames flow again */
    g_ticks+=4; set_entries(40); load_error=-EIO; attempts=dac_attempts();
    for (unsigned k=0;k<6;k++) { g_ticks+=17; assert(flip_frame((uint8_t)(40+k),&error)==1 && !error); }
    if (dac_attempts()!=attempts+DAC_FAIL_MAX || dac_dirty_end!=256) {
        printf("FAIL fx-wormsflick round 2: %u retries of a failing load (want %u), entries kept to %u\n",
               dac_attempts()-attempts,DAC_FAIL_MAX,dac_dirty_end);
        exit(1);
    }
    g_ticks+=DAC_DEFER_MS; display_present_poll(); assert(dac_attempts()==attempts+DAC_FAIL_MAX);
    load_error=0; g_ticks+=4; set_entries(41);
    assert(flip_frame(46,&error)==W32_DISPLAY_FRAME_RETRACE && !error && load_entry0==step_colour(41) && !dac_dirty_end);
    r2_unlease();
    puts("PASS fx-wormsflick round 2 failed loads: entries kept dirty (merged with newcomers), draining stops, no retrace "
         "answer without a successful load, retried by the next frame or the worker, at most 4 times before the next PALETTE");
}
static void round2_finding3(void)
{
    uint32_t error;
    /* 3. Review finding 3 at the service: only an observed retrace is a
     * retrace. The provider's checked wait answers -ENODEV (CRTC stopped)
     * or -ETIMEDOUT (no transition within its bound): the load and the
     * frame go, without the answer; after a timeout the next loads skip
     * the wait for DAC_VBLANK_BACKOFF_MS. */
    r2_lease(900000);
    g_ticks+=4; set_entries(50); retrace_error=-ENODEV;
    assert(flip_frame(50,&error)==1 && !error && !load_at_retrace && load_entry0==step_colour(50));
    assert(record.palette.crtc_off==1 && !record.palette.timeouts);
    retrace_error=0; g_ticks+=4; set_entries(51); unsigned waits_before=retrace_waits;
    assert(flip_frame(51,&error)==W32_DISPLAY_FRAME_RETRACE && retrace_waits==waits_before+1); /* no backoff */
    g_ticks+=4; set_entries(52); retrace_error=-ETIMEDOUT;
    assert(flip_frame(52,&error)==1 && !error && record.palette.timeouts==1);
    retrace_error=0; waits_before=retrace_waits; g_ticks+=4; set_entries(53);
    if (flip_frame(53,&error)!=1 || retrace_waits!=waits_before || load_entry0!=step_colour(53) || record.palette.backoff!=1) {
        printf("FAIL fx-wormsflick round 2: no backoff after a timed-out retrace wait (waits %u)\n",retrace_waits-waits_before);
        exit(1);
    }
    for (unsigned k=0;k<60;k++) { g_ticks+=17; assert(flip_frame((uint8_t)k,&error)==1 && !error); }
    g_ticks+=4; set_entries(54);
    assert(flip_frame(54,&error)==W32_DISPLAY_FRAME_RETRACE && load_at_retrace); /* the backoff is over */
    present_palette_sync_record[0]=0;
    g_ticks+=2100; assert(flip_frame(55,&error)==1 && !error); /* closes the record window */
    printf("TRACE fx-wormsflick round 2 %s\n",present_palette_sync_record);
    assert(strstr(present_palette_sync_record,"[display] present-palette-sync at=periodic timeouts=1 crtc_off=1 backoff=1 load_err=0 "));
    r2_unlease();
    puts("PASS fx-wormsflick round 2 checked retrace: a stopped CRTC or a timed-out wait is no retrace (no "
         "W32_DISPLAY_FRAME_RETRACE, counted), a timeout backs the waits off for a second, present-palette-sync record");
}
static void wormsflick_round2(void)
{
    round2_finding1(); round2_finding2(); round2_finding4(); round2_finding3();
}
#ifndef DISPLAY_FRAMES_MAIN
#define DISPLAY_FRAMES_MAIN main
#endif
static void modeseam_indexed(void)
{
    lease_extra=0x105;
    lease_mode(0x105,(struct ciuki_present_surface){640,480,640,640*480,CIUKI_PRESENT_INDEX8},1);
    dac_error=0;dac_nested=false;
    struct ciuki_w32_display_args q=palette_call(&game_thread,0,256,0xffffff);
    assert(!q.error && dac_table[0]==255 && dac_table[2]==255);
    q=(struct ciuki_w32_display_args){.action=W32_DISPLAY_COMPOSE,.first=W32_DISPLAY_BLACK,
        .pid=other.pid,.token=held.token,.generation=held.generation};
    frame_running=true;w32_display_call(&desk_thread,&q);assert(q.error==EBUSY);frame_running=false;
    q.error=q.result=0;w32_display_call(&desk_thread,&q);
    assert(!q.error && q.result && blacked && suspended && !composing);
    for(unsigned i=0;i<sizeof(dac_table);i++)assert(!dac_table[i]);
    const struct fb_device *fb=fbdev_get();
    for(unsigned y=0;y<fb->height;y++)for(unsigned x=0;x<fb->width;x++)assert(!fb->mapped[y*fb->pitch+x]);
    q=palette_call(&game_thread,0,1,0x123456);assert(q.error==EAGAIN);
    q=(struct ciuki_w32_display_args){.action=W32_DISPLAY_COMPOSE,
        .pid=other.pid,.token=held.token,.generation=held.generation};
    w32_display_call(&desk_thread,&q);assert(!q.error && !blacked && dac_table[0]==255);
    unlease();lease_extra=0;
    puts("PASS fx-modeseam indexed black: bright entry zero, busy frame retry, zeroed DAC and scanout, palette writes fenced, application palette resumed");
}
int DISPLAY_FRAMES_MAIN(int argc, char **argv)
{
    bool bench=argc>1 && !strcmp(argv[1],"--bench");
    if (bench) { costs(true); indexed_costs(true); return 0; }
#ifdef FLIP_VBE_FIXTURE
    flip_frames(); /* only the page flip runs with the firmware display start */
    flip_timing();
    soft_cursor_flip();
    native_mode_direct();
    free(expected); free(aperture); free(window); free(firmware_window);
    return 0;
#endif
    formats();
    indexed_lease();
    indexed_costs(false);
    indexed_capture();
    soft_cursor();
    soft_cursor_indexed();
    direct_frames();
    native16();
    flip_frames();
#ifndef FLIP_VBE_FIXTURE
    flip_wc_frames();
#endif
    flip_timing();
    soft_cursor_flip();
#ifndef FLIP_VBE_FIXTURE
    lease_cursor_parked_3d();
    lease_cursor_promoted();
    lease_cursor_promoted_flip();
    lease_cursor_queued_start();
    lease_cursor_round4();               /* fx-hlmenu4 round 4 */
    lease_cursor_promoted_taken_page();  /* fx-hlmenu4 round 4 */
    module_flip();
    refresh_query_test();
    marker_test();
#endif
    forced_full();
    cadence_record_test();
    wormsflick_frames();
    wormsflick_round2();
    costs(false);
    modeseam_indexed();
    free(expected); free(aperture); free(window); free(firmware_window);
    return 0;
}
