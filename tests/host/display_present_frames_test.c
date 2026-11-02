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

/* Host pages for the kernel's pmm tokens; P2V is redefined for the
 * included production file only. */
static uint8_t host_pages[8][4096] __attribute__((aligned(4096)));
static unsigned pages_out;
static void *host_p2v(uint32_t page) { assert(page && page<=8*4096 && !(page&4095)); return host_pages[page/4096-1]; }
uint32_t pmm_alloc(void) { for (unsigned i=0;i<8;i++) if (!(pages_out&(1u<<i))) { pages_out|=1u<<i; return (i+1)*4096; } return 0; }
void pmm_free(uint32_t page) { unsigned i=page/4096-1; assert(page && i<8 && (pages_out&(1u<<i))); pages_out&=~(1u<<i); }
uint32_t pmm_alloc_contig(uint32_t pages) { (void)pages; return 0; }

/* User memory: the fixture's own 1 KiB copy_from_user window below
 * USER_BASE (palette records), the frame buffer at USER_BASE. */
#define USER_BASE 0x400000u
static uint8_t user_frame[1024*768*4+4096];
static unsigned reads, read_bytes, pins_live;
int ua_pin(struct uaddr *u,struct ua_pin *pin,uint32_t base,uint32_t n,bool write)
{
    (void)u;(void)pin;(void)write;
    if (base<USER_BASE ? base>sizeof(user) || n>sizeof(user)-base :
        base-USER_BASE>sizeof(user_frame) || n>sizeof(user_frame)-(base-USER_BASE)) return -EFAULT;
    pins_live++; return 0;
}
void ua_unpin(struct uaddr *u,struct ua_pin *pin) { (void)u;(void)pin; assert(pins_live); pins_live--; }
int ua_read(const struct uaddr *u,void *out,uint32_t base,uint32_t n)
{
    (void)u;
    if (base<USER_BASE || base-USER_BASE>sizeof(user_frame) || n>sizeof(user_frame)-(base-USER_BASE)) return -EFAULT;
    reads++; read_bytes+=n; memcpy(out,user_frame+(base-USER_BASE),n); return 0;
}
int ua_write(const struct uaddr *u,uint32_t dst,const void *src,uint32_t n)
{ (void)u;(void)dst;(void)src;(void)n;return -EFAULT; }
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

static void lease_mode(uint16_t mode, struct ciuki_present_surface s, unsigned scale)
{
    fixture();
    g_boot.display.mode_count=3;
    g_boot.display.modes[2]=(struct ciuki_boot_display_mode){0x112,640,480,32,2576,1,0};
    desktop.state=other.state=PROC_LIVE; other.personality=PROC_WIN32;
    held=(struct ciuki_w32_display_args){.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=mode,.scale=scale,.surface=s};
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
    g_ticks+=20; /* past the 60 Hz pacing deadline */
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
static void same(const char *what)
{
    const struct fb_device *f=fbdev_get();
    for (unsigned y=0;y<f->height;y++)
        if (memcmp(f->mapped+(size_t)y*f->pitch,expected+(size_t)y*f->pitch,(size_t)f->width*(f->bpp/8))) {
            for (unsigned x=0;x<f->width*(f->bpp/8);x++)
                if (f->mapped[(size_t)y*f->pitch+x]!=expected[(size_t)y*f->pitch+x]) {
                    printf("FAIL %s: row %u byte %u got %02x expected %02x (%ux%ux%u pitch %u)\n",what,y,x,
                           f->mapped[(size_t)y*f->pitch+x],expected[(size_t)y*f->pitch+x],f->width,f->height,f->bpp,f->pitch);
                    break;
                }
            exit(1);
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

static void formats(void)
{
    static const uint16_t modes[]={0x112,0x111,0x118};
    static const unsigned widths[]={333,217,640,1};
    unsigned cases=0;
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
        }
        if (n==2) for (unsigned i=0;i<256;i++) { /* non-identity gamma, set like GAMMA does */
            gamma.red[i]=(uint16_t)((255-i)*257); gamma.green[i]=(uint16_t)(i*200); gamma.blue[i]=(uint16_t)((i*i)&0xffff);
        }
        assert(!present(0,0)); reference(NULL); same("full frame");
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
        unlease(); cases++;
        for (unsigned i=0;i<256;i++) gamma.red[i]=gamma.green[i]=gamma.blue[i]=(uint16_t)(i*257);
    }
    printf("PASS fx-swpresent pixels: %u leases (1024x768x32 pitch 4112, 640x480x32 pitch 2576, 640x480x16 pitch 1296; "
           "4 formats, scales 1-3, odd widths, pitch padding, gamma, palette) equal cvp_surface_blit, full and damaged\n",cases);
}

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
static struct cost measure(unsigned frames)
{
    struct cost c={0};
    lease_locks=presenter_locks=reads=read_bytes=preempts=0; unsigned drains=drain_calls;
    lock_observer=observe;
    struct timespec a,b; timespec_get(&a,TIME_UTC);
    uint64_t t0=__builtin_ia32_rdtsc();
    for (unsigned i=0;i<frames;i++) assert(!present(0,0));
    uint64_t t1=__builtin_ia32_rdtsc();
    timespec_get(&b,TIME_UTC);
    lock_observer=0;
    c.lease=lease_locks/frames; c.presenter=presenter_locks/frames; c.reads=reads/frames;
    c.read_bytes=read_bytes/frames; c.drains=(drain_calls-drains)/frames; c.preempts=preempts/frames;
    c.ns=((b.tv_sec-a.tv_sec)*1e9+(b.tv_nsec-a.tv_nsec))/frames; c.cycles=(double)(t1-t0)/frames;
    return c;
}
static void costs(bool bench)
{
    static const struct { uint16_t mode; const char *name; } targets[]={{0x112,"640x480x32"},{0x111,"640x480x16"}};
    for (unsigned i=0;i<2;i++) {
        struct ciuki_present_surface s={640,480,2560,640*480*4,CIUKI_PRESENT_XRGB8888};
        lease_mode(targets[i].mode,s,1); fill_source();
        assert(!present(0,0)); reference(NULL); same("bench frame");
        struct cost c=measure(bench ? 50 : 3);
        const struct fb_device *f=fbdev_get();
        unsigned scanout=f->width*f->height*(f->bpp/8);
        printf("cost 640x480 XRGB8888 -> %s: lease_locks=%u presenter_locks=%u ua_read=%u read_bytes=%u "
               "lfb_bytes=%u drains=%u preempt_points=%u host_ns=%.0f host_cycles=%.0f\n",
               targets[i].name,c.lease,c.presenter,c.reads,c.read_bytes,scanout,c.drains,c.preempts,c.ns,c.cycles);
        /* fx-swpresent bound: one user read per contiguous run and one lease
         * and one presenter hold per band, never per 256-pixel tile. */
        if (!bench) {
            assert(c.reads<=64 && c.presenter<=64 && c.lease<=72 && c.drains<=64);
            assert(c.read_bytes==640*480*4);
        }
        unlease();
    }
    if (!bench) puts("PASS fx-swpresent per-frame bounds: <=64 user reads, presenter and lease holds per 640x480 frame");
}
int main(int argc, char **argv)
{
    bool bench=argc>1 && !strcmp(argv[1],"--bench");
    if (bench) { costs(true); return 0; }
    formats();
    forced_full();
    costs(false);
    free(expected); free(aperture); free(window); free(firmware_window);
    return 0;
}
