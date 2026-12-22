/* Production register driver + production framebuffer renderer, ASan/UBSan.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_DRIVER_FIXTURE_PCI
#define FBDEV_FIXTURE_SLEEP
#define FBDEV_FIXTURE_EXTERNAL_PREEMPT
#define main framebuffer_regression_main
#define savage2d_init boot_init
#include "fbdev_test.c"
#undef savage2d_init
#undef main
#include "../../src/kernel/drivers/video/s3savage/savage2d.h"
#include <ciuki/cpu.h>
#include <time.h>
#include <assert.h>
#include <ciuki/work.h>
#include "../../assets/cursors/cursors.h"
static unsigned binding_claims, binding_pci_count;
static struct pci_func binding_gpu;
static bool binding_allowed;
static struct resource binding_resources[8];
static bool binding_port_conflict;
static unsigned binding_fail_activate, binding_fail_claim, binding_fail_release;
static const char *binding_successor[8];
static int binding_claim(enum res_type t,uint32_t start,uint32_t end,const char *owner,bool share)
{
    CHECK(!share && start<end);binding_claims++;
    if(!binding_allowed || binding_claims==binding_fail_claim || (t==RES_PORT && binding_port_conflict))return -EBUSY;
    unsigned h=!strcmp(owner,"savage-vga")?1:!strcmp(owner,"savage2d")?2:
        !strcmp(owner,"savage-cursor")?3:!strcmp(owner,"savage-offscreen")?4:!strcmp(owner,"savage-cob")?5:0;
    CHECK(h!=0);if(!h)return -EBUSY;
    if(binding_resources[h].owner && binding_resources[h].state!=RS_RELEASED && !binding_successor[h])return -EBUSY;
    gen_t generation=binding_resources[h].generation+2;
    binding_resources[h]=(struct resource){t,start,end,owner,generation,RS_CLAIMED,false};binding_successor[h]=NULL;return (int)h;
}
static const struct resource *binding_get(unsigned i)
{ return i>0 && i<8 ? &binding_resources[i] : registry_get(i); }
static int binding_activate(int h,gen_t g)
{ CHECK(h>0 && h<8 && binding_resources[h].generation==g);if((unsigned)h==binding_fail_activate)return -EIO;binding_resources[h].state=RS_ACTIVE;return 0; }
static int binding_quarantine(int h,gen_t g)
{ CHECK(h>0 && h<8 && binding_resources[h].generation==g);binding_resources[h].state=RS_QUARANTINED;binding_successor[h]=NULL;return 0; }
static int binding_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{ CHECK(h>0 && h<8 && binding_resources[h].generation==g);binding_resources[h].state=RS_QUIESCING;return proof(h,g)?0:-EIO; }
static int binding_release(int h,uint32_t g)
{ CHECK(h>0 && h<8 && binding_resources[h].generation==g);if((unsigned)h==binding_fail_release)return -EIO;binding_resources[h].state=RS_RELEASED;return 0; }
static int binding_offer_takeover(int h,gen_t g,const char *owner,registry_idle_proof_fn proof)
{ CHECK(h>0 && h<8 && binding_resources[h].generation==g);binding_resources[h].state=RS_QUARANTINED;if(!proof(h,g))return -EIO;binding_successor[h]=owner;return 0; }
static __attribute__((unused)) bool binding_available(unsigned h)
{ return binding_resources[h].state==RS_RELEASED || binding_successor[h]; }
static uint8_t test_inb(uint16_t);
static void test_outb(uint16_t,uint8_t);
static bool binding_wc;   /* fx-animfluid round 4: the framebuffer MTRR covers the off-screen rows */
static __attribute__((unused)) void *binding_reserve(uint32_t capacity)
{ CHECK(capacity==SAVAGE_MMIO_BYTES || capacity==PAGE_SIZE || binding_wc); return (void *)(uintptr_t)0x1000; }
/* fx-kmod K2 (KM10.5): SAVAGE.CKM's exit gives each window of this load back (owner.c
 * savage2d_module_release): the fixture's windows all start at 0x1000 (binding_reserve). */
static __attribute__((unused)) unsigned window_releases;
/* engine_ddx.c (linked by test_savage_owner.py; weak for the fixtures that link fewer sources) */
extern void savage_engine_ddx_module_release(void) __attribute__((weak));
void vmm_release_mmio(void *window,uint32_t capacity)
{ CHECK(window==(void *)(uintptr_t)0x1000 && capacity); window_releases++; }   /* registers, cursor, sweep, WC alias */
#define registry_claim binding_claim
#define registry_get binding_get
#define registry_activate binding_activate
#define registry_quarantine binding_quarantine
#define registry_quiesce binding_quiesce
#define registry_release binding_release
#define registry_offer_takeover binding_offer_takeover
#define inb test_inb
#define outb test_outb
#define vmm_reserve_mmio binding_reserve
#include "../../src/kernel/fs/vfs.h"
/* fbdev_test.c supplies the registry status fixture (nothing retained).
 * This VFS models only the family's files; the common ownership marker and
 * status/retry run on the committed/cache store in display_runtime_marker_test.c
 * and display_attempt_test.c, and the registry/fbdev lifecycle in
 * isofallback_display_test.c. Do not bind the common store to this one-file seam. */
#define display_attempt_prepare savage_unused_attempt_prepare
#define display_attempt_runtime savage_unused_attempt_runtime
#include "../../src/kernel/drivers/video/attempt.c"
#undef display_attempt_runtime
#undef display_attempt_prepare
static __attribute__((unused)) void *sweep_alloc(size_t n) { return calloc(1,n); }
static __attribute__((unused)) void sweep_free(void *p,size_t n) { (void)n; free(p); }
#define fs_contig_alloc sweep_alloc
#define fs_contig_free sweep_free
/* fx-modeset round 2 (F3): the handover's hide/unmap failures. refuse: the
 * upstream unmap's refusal with a DDX error held (savage_ddx_commit returns
 * -16 and changes nothing); partial: the unmap ran but its platform release
 * failed; quiesce: the cursor hide's transport error. */
static int modeset_commit_fault; /* 1 refuse, 2 partial */
static int modeset_quiesce_fault;
static int modeset_ddx_commit(struct savage_ddx *d)
{
    if (modeset_commit_fault==1) return -16;
    int e=savage_ddx_commit(d);
    return modeset_commit_fault==2 && !e ? -5 : e;
}
static int modeset_ddx_quiesce(struct savage_ddx *d)
{ return modeset_quiesce_fault ? modeset_quiesce_fault : savage_ddx_cursor_quiesce(d); }
#define savage_ddx_commit modeset_ddx_commit
#define savage_ddx_cursor_quiesce modeset_ddx_quiesce
#include "../../src/kernel/drivers/video/s3savage/owner.c"
#undef savage_ddx_commit
#undef savage_ddx_cursor_quiesce
#undef fs_contig_alloc
#undef fs_contig_free
#undef registry_claim
#undef registry_get
#undef registry_activate
#undef registry_quarantine
#undef registry_quiesce
#undef registry_release
#undef registry_offer_takeover
#undef inb
#undef outb
#undef vmm_reserve_mmio

static struct bootlog_stats sweep_log;
static bool sweep_raw;
static int sweep_raw_error,sweep_sync_error;
static unsigned sweep_raw_calls,sweep_sync_calls;
void bootlog_snapshot(struct bootlog_stats *s) { *s=sweep_log; }
bool blackbox_available(void) { return sweep_raw; }
int blackbox_checkpoint(void) { sweep_raw_calls++;return sweep_raw_error; }
int bootlog_sync(bool (*cancel)(void *),void (*pause)(void *),void *ctx)
{
    CHECK(cancel && pause);sweep_sync_calls++;
    return cancel(ctx) ? -EAGAIN : sweep_sync_error;
}
void task_sleep_ms(uint32_t ms) { CHECK(ms==1);g_ticks++; }
static __attribute__((unused)) void sweep_persistence(void)
{
    uint64_t until=UINT64_MAX;
    CHECK(sweep_checkpoint(&until)==-ENODEV && !sweep_raw_calls && !sweep_sync_calls);
    sweep_raw=true;
    CHECK(sweep_checkpoint(&until)==-EIO && sweep_raw_calls==1 && !sweep_sync_calls);
    sweep_log.active=true;sweep_log.dropped=1;
    CHECK(sweep_checkpoint(&until)==-EIO && !sweep_sync_calls);
    sweep_log.dropped=0;sweep_log.error=-EROFS;
    CHECK(sweep_checkpoint(&until)==-EROFS && !sweep_sync_calls);
    sweep_log.error=0;sweep_raw_error=-EIO;
    CHECK(sweep_checkpoint(&until)==-EIO && !sweep_sync_calls);
    sweep_raw_error=0;sweep_sync_error=-EAGAIN;
    CHECK(sweep_checkpoint(&until)==-EAGAIN && sweep_sync_calls==1);
    sweep_sync_error=0;
    CHECK(!sweep_checkpoint(&until) && sweep_sync_calls==2);
    until=0;
    CHECK(sweep_checkpoint(&until)==-EAGAIN && sweep_sync_calls==3);
    puts("Savage evidence boundary: absent/raw/disk/drop/sync failure refuses commands; both durable sinks and independent deadline checked PASS");
}
/* fx-animfluid round 4: mtrr_framebuffer_extend and the WC alias (owner.c
 * offscreen_map); the alias is a host buffer standing for the rows. */
static unsigned binding_wc_extends, binding_wc_aliases;
static uint32_t binding_wc_phys, binding_wc_bytes, binding_wc_extent;
static uint8_t binding_wc_rows[4u << 20];
bool mtrr_framebuffer_extend(uint32_t phys, uint32_t bytes)
{ binding_wc_extends++; binding_wc_extent=bytes; CHECK(phys==device.phys); return binding_wc; }
void *vmm_alias_write_combined(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes)
{
    CHECK(window && capacity>=bytes && binding_wc);
    binding_wc_aliases++; binding_wc_phys=phys; binding_wc_bytes=bytes;
    return bytes<=sizeof(binding_wc_rows) ? binding_wc_rows : NULL;
}
unsigned pci_count(void) { return binding_pci_count; }
const struct pci_func *pci_get(unsigned i) { return i<binding_pci_count ? &binding_gpu : NULL; }
void *vmm_map_mmio(uint32_t p, uint32_t n, bool uc) { (void)p; (void)n; (void)uc; return NULL; }
static uint8_t binding_window[SAVAGE_MMIO_BYTES],binding_cursor[PAGE_SIZE];
void *vmm_replace_mmio(void *w,uint32_t c,uint32_t p,uint32_t n)
{ (void)w;CHECK(n==c);if(n==PAGE_SIZE)return binding_cursor;CHECK(c==SAVAGE_MMIO_BYTES && p==(binding_gpu.bar[0]&~15u));return binding_window; }
int udelay(uint32_t us) { CHECK(us<=500); return 0; }
static bool marker_thread_running;
static unsigned normal_yields __attribute__((unused)), device_work_requests;
static void (*init_interleave)(void);
void task_yield(void)
{
    CHECK(marker_thread_running && !probing && !locks);
    normal_yields++;
    if (accel_initializing && init_interleave) init_interleave();
}
void kwork_yield(void) { CHECK(false); }
static unsigned boot_calls __attribute__((unused));
bool kwork_queue(kwork_fn fn, void *arg)
{ (void)fn; (void)arg; device_work_requests++; CHECK(false); return false; }
static __attribute__((unused)) void marker_thread_step(void)
{
    CHECK(!marker_thread_running && marker_worker.prio==P_NORMAL);
    marker_thread_running=true;
    struct task *was=g_current; g_current=&marker_worker;
    accel_marker_run();
    g_current=was;
    marker_thread_running=false;
}

/* Durable settings boundary: distinguish cache bytes from committed bytes.
 * An interrupted attempt is tested by retaining only disk_marker. */
static struct vfs settings_vfs;
static struct fat_volume settings_volume;
static char disk_marker[64], cache_marker[64];
static unsigned disk_size, cache_size, marker_commits;
static unsigned activation_marker_commits=1;
static bool marker_exists, table_open, marker_open, marker_error, clear_error;
static unsigned marker_fault;
static char last_marker_path[80];
static bool registry_setting_present;
static int32_t registry_setting;
bool kernel_registry_int(struct vfs *v,const char *key,const char *name,int32_t *out)
{
    CHECK(v==&settings_vfs && !strcmp(key,"System\\Display\\Savage") && !strcmp(name,"EngineConfig"));
    if (!registry_setting_present) return false;
    *out=registry_setting; return true;
}
static uint32_t marker_cost_us;
static void marker_delay(void);
/* fx-q3cpu round 8: the shadow=1 status area's own attempt file (owner.c
 * area_attempt_run, key "shadow-area"), committed apart from the 2D marker.
 * write_error fails its open (a marker that cannot be written). */
static struct { unsigned disk_size, cache_size, commits; bool exists, open, write_error; } area_marker;
static bool area_marker_path(const char *path) { return strstr(path,"accel-shadow-area-5333-")!=NULL; }
int vfs_table_init(struct vfs *v, struct vfs_table *t, unsigned drive)
{ CHECK(v==&settings_vfs && drive==2 && !table_open); if (marker_fault==1) return -FS_ENOMEM; table_open=true; t->vfs=v; return 0; }
void vfs_table_destroy(struct vfs_table *t)
{ CHECK(t==attempt_table && table_open && !marker_open && !area_marker.open); table_open=false; }
int vfs_stat(struct vfs_table *t, const char *path, struct fat_entry *e)
{
    CHECK(t==attempt_table); if (!strcmp(path,"C:/System/Settings/" LEGACY_ATTEMPT_LEAF)) return -FS_ENOENT;   /* fx-folderids: layout 0 here; display_attempt_test.c runs both */
    if (area_marker_path(path)) { e->size=area_marker.disk_size; return area_marker.exists ? 0 : -FS_ENOENT; }
    CHECK(strstr(path,"accel-s3savage-5333-")); if (marker_fault==2) return -FS_EIO; e->size=disk_size; return marker_exists ? 0 : -FS_ENOENT;
}
int vfs_open(struct vfs_table *t,const char *path,unsigned flags,enum vfs_share deny,uint8_t attr)
{
    if (area_marker_path(path)) {
        CHECK(t==attempt_table && !strcmp(path,"C:/System/Settings/accel-shadow-area-5333-8c2e.cfg") &&
              (flags==(VFS_WRITE|VFS_CREATE) || flags==VFS_WRITE) && deny==VFS_DENY_ALL && !attr && !marker_open);
        if (area_marker.write_error) return -FS_EIO;
        area_marker.open=true; area_marker.cache_size=area_marker.disk_size; return 0;
    }
    /* fx-q3cpu round 6: attempt.c names the marker through the SETTINGS
     * folder ID (C:/System/Settings without a native layout). */
    CHECK(t==attempt_table && (!strcmp(path,"C:/System/Settings/accel-s3savage-5333-8c2e.cfg") || !strcmp(path,"C:/System/Settings/accel-s3savage-5333-8a22.cfg")) && (flags==(VFS_WRITE|VFS_CREATE) || flags==VFS_WRITE) && deny==VFS_DENY_ALL && !attr);
    if (marker_error) return -FS_EIO;
    snprintf(last_marker_path,sizeof(last_marker_path),"%s",path);
    marker_open=true; memcpy(cache_marker,disk_marker,sizeof(cache_marker)); cache_size=disk_size; return 0;
}
int vfs_read(struct vfs_table *t,int fd,void *buf,size_t n,size_t *done)
{ (void)t;(void)fd;(void)buf;(void)n;(void)done; CHECK(false); return -FS_EIO; }
int vfs_write(struct vfs_table *t,int fd,const void *buf,size_t n,size_t *done)
{
    if (area_marker.open) {
        CHECK(t==attempt_table && fd==0 && n==14 && !memcmp(buf,"accel=attempt\n",14) && !locks && !initializing);
        area_marker.cache_size=(unsigned)n; *done=n; return 0;
    }
    CHECK(t==attempt_table && fd==0 && marker_open && !locks && !initializing);
    CHECK((n==14 || n==30) && !memcmp(buf,"accel=attempt\n",14));
    if (n==30) CHECK(!memcmp((const char *)buf+14,"status=",7) && ((const char *)buf)[29]=='\n');
    memcpy(cache_marker,buf,n); cache_size=n; *done=marker_fault==3 ? n-1 : n; return marker_fault==4 ? -FS_EIO : 0;
}
int vfs_truncate(struct vfs_table *t,int fd,uint64_t n)
{
    if (area_marker.open) { CHECK(t==attempt_table && fd==0 && !n); area_marker.cache_size=0; return 0; }
    CHECK(t==attempt_table && fd==0 && marker_open && !n); cache_size=0; return 0;
}
int vfs_commit(struct vfs_table *t,int fd)
{
    if (area_marker.open) {
        CHECK(t==attempt_table && fd==0);
        area_marker.disk_size=area_marker.cache_size; area_marker.exists=true; area_marker.commits++; return 0;
    }
    CHECK(t==attempt_table && fd==0 && marker_open);
    marker_delay();
    if ((!cache_size && clear_error) || marker_fault==5) return -FS_EIO;
    memcpy(disk_marker,cache_marker,sizeof(disk_marker)); disk_size=cache_size; marker_exists=true; marker_commits++; return 0;
}
int vfs_close(struct vfs_table *t,int fd)
{
    if (area_marker.open) { CHECK(t==attempt_table && fd==0); area_marker.open=false; return 0; }
    CHECK(t==attempt_table && fd==0 && marker_open); marker_open=false; return marker_fault==6 ? -FS_EIO : 0;
}

struct model {
    uint32_t reg[SAVAGE_MMIO_BYTES/4], packet[16];
    uint8_t gc[9],attr[21],dac[768],gi,ai;unsigned dac_at;bool attr_flip;
    uint32_t bci_gbd[2], gbd_history[4][2];
    unsigned register_packets, fail_after_gbd, late_setup_fault;
    bool ignore_gbd, ignore_first_gbd, gbd_busy, require_gbd_enable, t23_bit3_conflict;
    uint8_t cr[256], cursor_page[4096], colour[2][3];
    unsigned words, expected, packets, fault_count, busy, cr_writes, colour_at;
    uint8_t cr_sequence[128];
    bool stuck, frozen, bad_readback, fail_after_submit, partial, locked, dead, wrong_offset, delay_failed, bci_locked;
    uint8_t misc, seq[256], seq_index;
    uint8_t vga_enable, cr_index;
    bool alias_dead, mmio_enable_failed, locked39, decorated, reserved_readbacks, pipe_locked, alias_lock_mismatch;
    bool ddx_reprogramming;
    unsigned reset_fault, cr66_reads;
    unsigned port_reads, port_writes, alias_reads, alias_writes, engine_writes, reset_engine_writes;
    unsigned port_cr_reads[256];
    unsigned status_reads, delays, reset_phase;
    bool contradictory;
    bool control_reserved;
    uint64_t reset_set_us, reset_clear_us, last_status_us, first_status_us, idle_after_us;
    uint32_t status_value;
    uint64_t us;
    bool exact_clock, last_status_busy;
    bool strict_window, window_locked, postreset_enable, gbd_reserved, ignore_fill, depth_locked, corrupt_high, recover_on_final;
    bool clear_on_reset; /* fx-accellost: a CR66 engine reset ends a stuck engine */
    bool reset_memory_controls; /* non-mobile GEReset preservation oracle */
    /* fx-t29 hypothesis under test, not a documented erratum: the BCI
     * disable of SavageInitialize2DEngine changes what a CR66 reset left
     * (MM48C60 07c00000): status_value becomes bci_off_status (nonzero).
     * production_fault/production_reads (fx-t29 review): io.fault runs
     * the production hw_fault at runtime too, and register reads go
     * through the production window (all ones once it is revoked). */
    uint32_t bci_off_status;
    bool production_fault, production_reads;
    unsigned half_reads, half_writes, dead_window_writes, dword_2d_reads;
    struct { uint32_t reg, value; } setup[64];
    unsigned setup_count;
    uint32_t deferred[32];
    unsigned deferred_count, event_reads, events, waits;
    uint64_t parser_due_us;
    bool async_parser, replaying, event_stuck, event_zero, event_wrong, event_dead, wait_seen;
    /* Empirical failure injection, not a documented SuperSavage latch:
     * capture CR50 colour lanes at the PM preamble. Upstream has selected
     * mode depth by then; the old CiukiOS ordering had not. MMIO and BCI
     * descriptor readbacks deliberately remain correct in this scenario. */
    bool depth_preamble_model, depth_preamble_seen;
    unsigned depth_preamble_bpp;
    /* f1-95, measured on the T23 and modelled as such, not a documented
     * erratum: the first colour RECT after a CR66 engine reset repeats the
     * colour's low byte over the pixel (a395ffa8 H sweep: only the first
     * candidate failed; five production boots: the only fill failed).
     * Later RECTs use the descriptor depth. colour_8bpp keeps every fill
     * at 8 bpp (the prime does not help); ignore_copy drops BitBLTs. */
    bool first_rect_8bpp, first_rect_pending, colour_8bpp, ignore_copy;
    uint32_t draw_log[8][8];
    unsigned draw_logged;
    /* f2-92: host colour images (CLIP_LR | SRC_COLOR), the on-chip queue's
     * occupancy as MM48C60 bits 20:0 (drained per status read; an entry
     * beyond 32 is an overflow), and engine-only rows below the screen. */
    bool fifo_model, image_corrupt, drop_offscreen;
    unsigned fifo_used, fifo_drain, fifo_peak, fifo_overflow;
    unsigned vram_rows, images, image_words;
    bool image_active;
    uint32_t image_left, image_right, image_x, image_y, image_w, image_h, image_row, image_word, image_row_words;
    /* fx-deskaccel round 5: XAA scanline colour expansion (SRC_MONO): one
     * DWORD-padded row per X_Y/W_H, later rows as bare X_Y/W_H pairs
     * (SavageSubsequentColorExpandScanline). Their 12-bit fields
     * (BCI_X_Y/BCI_W_H mask 0x0FFF0FFF) never look like a command header. */
    bool mono_active, mono_cont, mono_transparent;
    uint32_t mono_fg, mono_bg, mono_xy, mono_words, mono_rows;
    unsigned mono_cont_words;
};
static struct model m;
static struct savage2d test_engine;
/* f1-95 self-test: prime 8x2 fill, marker 4x2 fill, 4x2 BitBLT. */
#define PROBE_DRAWS 3u
/* fx-followups7 (q3dm17 F1): hw_clock_case reads the TSC from this value. */
static bool tsc_override; static uint64_t tsc_override_cycles;
uint64_t ktime_cycles(void) { return tsc_override ? tsc_override_cycles : m.us * 1000; }
static __attribute__((unused)) void marker_delay(void) { CHECK(!locks && !initializing); m.us+=marker_cost_us; }
static __attribute__((unused)) void marker_before_register(void)
{
    if (initializing)
        CHECK(disk_size==14 && marker_commits==activation_marker_commits && !marker_open && !table_open && locks==(probing ? 1u : 0u));
}
static void execute_packet(struct model *p)
{
    uint32_t h=p->packet[0],desc=p->reg[0x816c/4];unsigned at=1;
    if((h&0x1c00)==0xc00 || (h&0x1c00)==0x1400){assert(!p->packet[at]);desc=p->packet[at+1];at+=2;}
    else if((h&0x1c00)==0x800)desc=p->reg[0x8174/4];
    bool copying=(h&0x1e0)==0x20 || (h&0x1e0)==0x100,pattern=(h&3)==3;
    unsigned rop=(h>>16)&255,bytes=(desc>>16&255)/8;
    CHECK(bytes==1 || bytes==2 || bytes==4);
    uint32_t color=(h&0x8000)?p->packet[at++]:rop==255?UINT32_MAX:0,background=0;
    if(pattern)background=p->packet[at++];
    uint32_t src=copying?p->packet[at++]:0,dst=p->packet[at++],size=p->packet[at++];
    unsigned width=size&4095,height=size>>16;
    for(unsigned y=0;y<height;y++)for(unsigned x=0;x<width;x++) {
        int dx=(dst&4095)+((h&XP)?(int)x:-(int)x),dy=(dst>>16)+((h&YP)?(int)y:-(int)y);
        CHECK(dx>=0 && dy>=0 && (unsigned)dx<device.width && (unsigned)dy<(p->vram_rows?p->vram_rows:device.height));
        uint8_t *to=device.mapped+(unsigned)dy*device.pitch+(unsigned)dx*bytes;
        if(copying){
            int sx=(src&4095)+((h&XP)?(int)x:-(int)x),sy=(src>>16)+((h&YP)?(int)y:-(int)y);
            CHECK(sx>=0 && sy>=0);if(!p->ignore_copy)memmove(to,device.mapped+(unsigned)sy*device.pitch+(unsigned)sx*bytes,bytes);
        } else {
            uint32_t c=color;
            if(pattern){unsigned row=(unsigned)dy&7;uint8_t bits=(uint8_t)(p->packet[at+row/4]>>((row%4)*8));if(!(bits&(0x80u>>((unsigned)dx&7))))c=background;}
            for(unsigned k=0;k<bytes;k++)to[k]=rop==0x55?(uint8_t)~to[k]:(uint8_t)(c>>(8*k));
            if(p->corrupt_high && bytes==4)to[3]=0x66;
        }
        if(p->partial && x==width/2)return;
    }
}
static void model_write(void *,uint32_t,uint32_t);
/* f2-92: one host data dword of a SRC_COLOR image: little-endian pixels of
 * the current row, the row padded to a dword; CLIP_LR discards columns. */
static __attribute__((unused)) void image_word(struct model *p, uint32_t value)
{
    unsigned bytes=device.bpp/8, rows=p->vram_rows ? p->vram_rows : device.height;
    for (unsigned b=0;b<4;b+=bytes) {
        uint32_t column=(p->image_word*4u+b)/bytes;
        if (column>=p->image_w) break;
        uint32_t x=p->image_x+column, y=p->image_y+p->image_row;
        if (x<p->image_left || x>p->image_right) continue;
        CHECK(x<device.width && y<rows);
        if (p->drop_offscreen && y>=device.height) continue;
        uint8_t *dst=device.mapped+y*device.pitch+x*bytes;
        for (unsigned k=0;k<bytes;k++) dst[k]=(uint8_t)(value>>((p->image_corrupt ? b : b+k)*8));
    }
    p->image_words++;
    if (++p->image_word==p->image_row_words) { p->image_word=0; p->image_row++; }
    if (p->image_row==p->image_h) { p->image_active=false; p->packets++; p->busy=3; p->images++; }
}
/* fx-deskaccel round 5: one DWORD of a SRC_MONO scanline: bytes in memory
 * order, MSB first in each byte (savage_xaa.c 293-312), clipped by CLIP_LR. */
static void mono_word(struct model *p, uint32_t value)
{
    unsigned bytes=device.bpp/8, rows=p->vram_rows ? p->vram_rows : device.height;
    for (unsigned bit=0;bit<32;bit++) {
        uint32_t column=p->image_word*32u+bit, x=p->image_x+column, y=p->image_y;
        if (column>=p->image_w || x<p->image_left || x>p->image_right) continue;
        int on=((uint8_t)(value>>(bit/8*8))&(0x80u>>(bit%8)))!=0;
        if (!on && p->mono_transparent) continue;
        CHECK(x<device.width && y<rows);
        uint32_t c=on ? p->mono_fg : p->mono_bg;
        uint8_t *dst=device.mapped+y*device.pitch+x*bytes;
        for (unsigned k=0;k<bytes;k++) dst[k]=(uint8_t)(c>>(8*k));
    }
    p->image_words++;
    if (++p->image_word==p->image_w/32u) {
        p->image_word=0; p->mono_active=false; p->mono_cont=true; p->mono_cont_words=0;
        p->packets++; p->busy=3; p->mono_rows++;
    }
}
static __attribute__((unused)) void model_progress(struct model *p)
{
    /* Inject a delayed parser independently of the register being polled.
     * WAIT_2D precedes tag publication (X.Org ShadowWait / DRM emit_event).
     * The idle-before-acceptance interval is a hypothesis under test, not a
     * documented SuperSavage erratum or a measured T23 latency. */
    if (!p->deferred_count || p->replaying || p->event_stuck || p->us<p->parser_due_us) return;
    p->replaying=true;
    for (unsigned i=0;i<p->deferred_count;i++)
        model_write(p,SAVAGE_BCI+i*4,p->deferred[i]);
    p->replaying=false; p->deferred_count=0;
}
static __attribute__((unused)) uint32_t model_read(void *ctx,uint32_t offset)
{
    struct model *p=ctx;
    if (p->production_reads && !registers) return UINT32_MAX;
    CHECK(offset<SAVAGE_MMIO_BYTES && !(offset&3u));
    marker_before_register();
    /* A queued bus write is accepted as UC status reads consume bus time. */
    if(p->deferred_count && !p->frozen)p->us++;
    model_progress(p);
    uint32_t value;
    if (offset==SAVAGE_EVENT_STATUS) {
        CHECK(!(p->cr[0x66]&2u));
        p->event_reads++;
        value=p->event_dead ? UINT32_MAX : p->event_zero ? 0 :
            p->event_wrong ? (p->reg[offset/4]^0x100u) : p->reg[offset/4];
    } else if (offset==SAVAGE_STATUS) {


        p->last_status_us=p->us; p->status_reads++;
        if (p->status_reads==1) p->first_status_us=p->us;
        if (p->fifo_model) p->fifo_used=p->fifo_used>p->fifo_drain ? p->fifo_used-p->fifo_drain : 0;
        if (p->dead) value=UINT32_MAX;
        else if (p->wrong_offset || p->stuck) value=0;
        else if (p->idle_after_us && p->us-p->first_status_us<p->idle_after_us)
            value=(p->status_value ? p->status_value : 0x00e00000u) | 1u;
        else if (p->busy) { p->busy--; value=(p->status_value ? p->status_value : 0x00e00000u)|1u; }
        else if (p->contradictory && p->status_reads>1) value=0x004e0000;
        else value=p->status_value ? p->status_value : 0x00e00000u;
        if (p->fifo_model && value!=UINT32_MAX) value|=p->fifo_used;
        if (p->deferred_count && value!=UINT32_MAX) value|=p->deferred_count;
        p->last_status_busy = p->busy || (value & 0x1ffffu);
    } else {

        value=p->dead ? UINT32_MAX : p->reg[offset/4];

        if (offset==BCI_CONTROL && p->control_reserved) value|=0x4000;
        if (offset==0x816c && p->bad_readback) value^=16u;
        if (p->strict_window && offset>=0x8100 && offset<0x8180) {
            p->dword_2d_reads++;
            value=(value&0xffffu)|0xbadc0000u; /* unsupported upper half */
        }
    }
    return value;
}
static __attribute__((unused)) bool window_live(struct model *p)
{
    return !p->strict_window || (!p->window_locked &&
        (p->vga_enable&1) && (p->misc&1) && (p->cr[0x38]&0xcc)==0x48 &&
        (p->cr[0x39]&0xe0)==0xa0 && (p->cr[0x40]&1) && p->cr[0x31]==0x0c &&
        p->seq[0x08]==6 && p->seq[0x26]==0x40);
}
static __attribute__((unused)) void setup_write(struct model *p, uint32_t reg, uint32_t value)
{
    if (p->setup_count<ARRAY_SIZE(p->setup)) { p->setup[p->setup_count].reg=reg; p->setup[p->setup_count].value=value; }
    p->setup_count++;
}
static __attribute__((unused)) void model_write(void *ctx,uint32_t offset,uint32_t value)
{
    struct model *p=ctx;
    marker_before_register();
    if (!p->replaying) p->engine_writes++;
    CHECK(offset<SAVAGE_MMIO_BYTES && !(offset&3u));
    if (offset>=SAVAGE_BCI && offset<SAVAGE_BCI+120*1024) {
        CHECK((p->reg[BCI_CONTROL/4]&8u)!=0);
        if (p->fifo_model && !p->replaying) {
            /* fx-savagecob: MM48C18 bit 2 enables the 128 KiB overflow buffer. */
            unsigned capacity=BCI_FIFO_WORDS+((p->reg[BCI_CONTROL/4]&4u) ? SAVAGE_COB_BYTES/4u : 0u);
            if (++p->fifo_used>capacity) p->fifo_overflow++;
            if (p->fifo_used>p->fifo_peak) p->fifo_peak=p->fifo_used;
        }
        if (p->image_active) { image_word(p,value); return; }
        if (p->mono_active) { mono_word(p,value); return; }
        if (p->mono_cont && !p->words) {
            if (!(value&0xf000f000u)) {
                if (!p->mono_cont_words++) { p->mono_xy=value; return; }
                CHECK(((value>>16)&4095u)==1 && (value&4095u) && !((value&4095u)%32u));
                p->image_x=p->mono_xy&4095u; p->image_y=(p->mono_xy>>16)&4095u; p->image_w=value&4095u;
                p->image_word=0; p->mono_active=true; p->mono_cont=false; return;
            }
            CHECK(!p->mono_cont_words); p->mono_cont=false;
        }
        if (p->async_parser && !p->replaying) {
            CHECK(p->deferred_count<ARRAY_SIZE(p->deferred));
            if (!p->deferred_count) p->parser_due_us=p->us+10;
            p->deferred[p->deferred_count++]=value;
            return;
        }
        if (!p->words && value==0xc0020000u) {
            p->waits++; p->wait_seen=true; return;
        }
        if (!p->words && (value&0xffff0000u)==0x98000000u) {
            CHECK(p->wait_seen && (value&0xffffu));
            p->events++; p->wait_seen=false;
            if (!p->event_stuck) p->reg[SAVAGE_EVENT_STATUS/4]=value&0xffffu;
            return;
        }
        /* FIFO addresses do not select registers. A burst may contain
         * several commands, each with its own header and word count. */
        unsigned at=p->words;
        CHECK(at<16);

        p->packet[at]=value;
        if (!at) {
            if ((value&0xff000000u)==0x96000000u) {
                p->expected=1+((value>>16)&255u);CHECK(p->expected<16);
            } else if ((value&0x1e0u)==0x40u) {
                /* RECT|XP|YP, ROP CC, CLIP_LR, SRC_COLOR, DEST_GBD only. */
                p->expected=4+(((value&0x1c00u)==0xc00 || (value&0x1c00u)==0x1400)?2:0);
            } else if ((value&0x1e0u)==0x60u) {
                /* fx-deskaccel round 5: SRC_MONO: [PBD lo/hi], CLIP_LR, [fg], [bg], X_Y, W_H. */
                CHECK(value&0x4000u);
                p->expected=1+(((value&0x1c00u)==0xc00 || (value&0x1c00u)==0x1400)?2:0)+1+((value&0x8000u)?1:0)+((value&0x200u)?0:1)+2;
            } else {
                unsigned dest=((value&0x1c00u)==0xc00 || (value&0x1c00u)==0x1400)?2:0;
                bool copy=(value&0x1e0u)==0x20 || (value&0x1e0u)==0x100;
                p->expected=1+dest+(copy?3:2+((value&0x8000u)?1:0))+((value&3u)==3u?3:0);
            }
        }
        if (++p->words==p->expected) {
            if ((p->packet[0]&0xff000000u)==0x96000000u) {
                unsigned reg=p->packet[0]&0xffffu,count=(p->packet[0]>>16)&255u;
                for(unsigned j=0;j<count;j++) {
                    unsigned index=reg+j;
                    if(index>=0xe0 && index<=0xe5) {
                        p->reg[(0x8168+(index-0xe0)*4)/4]=p->packet[j+1];
                        if(index<=0xe1)p->bci_gbd[index-0xe0]=p->packet[j+1];
                    }
                }
                p->register_packets++;
                p->busy=p->gbd_busy ? 3 : 0;
                if (p->fail_after_gbd && p->register_packets>=p->fail_after_gbd) p->stuck=true;
            } else if ((p->packet[0]&0x1e0u)==0x60u) {
                unsigned at=1+(((p->packet[0]&0x1c00u)==0xc00 || (p->packet[0]&0x1c00u)==0x1400)?2:0);
                CHECK(((p->packet[0]>>16)&255u)==0xccu);   /* SavageGetCopyROP(GXcopy) */
                p->image_left=p->packet[at]&4095u; p->image_right=(p->packet[at]>>16)&4095u; at++;
                p->mono_fg=(p->packet[0]&0x8000u) ? p->packet[at++] : 0;
                p->mono_transparent=(p->packet[0]&0x200u)!=0;
                p->mono_bg=p->mono_transparent ? 0 : p->packet[at++];
                p->image_x=p->packet[at]&4095u; p->image_y=(p->packet[at]>>16)&4095u; at++;
                p->image_w=p->packet[at]&4095u; CHECK(((p->packet[at]>>16)&4095u)==1 && p->image_w && !(p->image_w%32u));
                CHECK(p->image_left<=p->image_right);
                p->image_word=0; p->mono_active=true;
            } else if ((p->packet[0]&0x1e0u)==0x40u) {
                if (p->draw_logged<ARRAY_SIZE(p->draw_log))
                    memcpy(p->draw_log[p->draw_logged++],p->packet,sizeof(p->draw_log[0]));
                if((p->packet[0]&0x1c00u)==0xc00 || (p->packet[0]&0x1c00u)==0x1400) {
                    memmove(p->packet+1,p->packet+3,3*sizeof(uint32_t));p->packet[0]&=~0x1c00u;
                }
                p->image_left=p->packet[1]&4095u; p->image_right=(p->packet[1]>>16)&4095u;
                p->image_x=p->packet[2]&4095u; p->image_y=(p->packet[2]>>16)&4095u;
                p->image_w=p->packet[3]&4095u; p->image_h=(p->packet[3]>>16)&4095u;
                CHECK(p->image_w && p->image_h && p->image_left<=p->image_right);
                p->image_row=p->image_word=0;
                p->image_row_words=(p->image_w*(device.bpp/8)+3u)/4u;
                p->image_active=true;
            } else {
                if (p->draw_logged<ARRAY_SIZE(p->draw_log))
                    memcpy(p->draw_log[p->draw_logged++],p->packet,sizeof(p->draw_log[0]));
                if (!p->ignore_fill) execute_packet(p);
                p->packets++; p->busy=3;
                if (p->fail_after_submit) p->stuck=true;
            }
            p->words=0;
        }
    } else {
        setup_write(p,offset,value);
        if (offset>=0x8100 && offset<0x8180 && !window_live(p)) { p->dead_window_writes++; return; }
        if (offset==BCI_CONTROL && p->bci_locked) return;
        if (offset==BCI_CONTROL && p->bci_off_status && !(value&8u)) p->status_value=p->bci_off_status;
        if (offset==0x816c && p->depth_preamble_model &&
            !p->depth_preamble_seen && !(value&0xff0000u) && (value&1u)) {
            unsigned depth=p->cr[0x50]&0x30u;
            CHECK(depth!=0x20);
            p->depth_preamble_bpp=depth==0 ? 8 : depth==0x10 ? 16 : 32;
            p->depth_preamble_seen=true;
        }
        p->reg[offset/4]=offset==0x816c && p->strict_window ? value&GBD_READ_MASK : value;
    }
}
static uint16_t model_read16(void *ctx,uint32_t offset)
{ struct model *p=ctx;p->half_reads++;return (uint16_t)(p->reg[offset/4]>>((offset&2)*8)); }
static void model_write16(void *ctx,uint32_t offset,uint16_t value)
{ struct model *p=ctx;p->half_writes++;unsigned shift=(offset&2)*8;p->reg[offset/4]=(p->reg[offset/4]&~(65535u<<shift))|((uint32_t)value<<shift); }
static __attribute__((unused)) uint8_t chip_cr_read(struct model *p,uint8_t index)
{
    if (index==0x45) p->colour_at=0;
    uint8_t value=p->cr[index];
    if (p->decorated) {
        if (index==0x38) value|=0x20;
        if (index==0x39) value|=8;
    }
    if (p->reserved_readbacks) {
        if (index==0x40) value^=0x80;
        if (index==0x66 && (++p->cr66_reads&1u)) value|=0x44;
    }
    if (index==0x66 && p->reset_fault==3 && p->reset_phase) value^=1u;
    return value;
}
static __attribute__((unused)) void chip_cr_write(struct model *p,uint8_t index,uint8_t value)
{
    setup_write(p,0x100000u|index,value);
    if (p->cr_writes<sizeof(p->cr_sequence)) p->cr_sequence[p->cr_writes]=index;
    p->cr_writes++;
    if (index==0x4a || index==0x4b) {
        CHECK(p->colour_at<3);
        p->colour[index==0x4b][p->colour_at++]=value;
    }
    if (p->locked || (index==0x39 && p->locked39)) return;
    if (index>=0x40 && ((p->cr[0x38]&0xcc)!=0x48 || (p->cr[0x39]&0xe0)!=0xa0)) return;
    if (index==0x40 && p->mmio_enable_failed) value=(value&~1u)|(p->cr[0x40]&1u);
    if (index==0x50 && p->depth_locked) value=(value&~0x30u)|(p->cr[0x50]&0x30u);
    if (index==0x40 && p->reset_phase==2 && value==1) p->postreset_enable=true;
    if (index==0x66) {

        if (p->reset_fault==1) value&=~2u;
        if (p->reset_fault==2 && p->reset_phase) value|=2u;
        p->reset_phase=value&2u ? 1 : 2;
        if (value&2u) {
            p->ddx_reprogramming=true;
            p->words=p->deferred_count=0;
            if (p->clear_on_reset) { p->stuck=false; p->busy=0; }
            if (p->reset_memory_controls)
                for(unsigned i=0;i<4;i++) p->reg[(0x8200+4*i)/4]=0;
            p->postreset_enable=false;
            p->depth_preamble_seen=false;
            p->first_rect_pending=p->first_rect_8bpp;
            p->reset_set_us=0; p->reset_clear_us=0; p->status_reads=0;
            p->reset_engine_writes=p->engine_writes;
        }
    }
    p->cr[index]=value;
}
static __attribute__((unused)) bool alias_live(struct model *p) { return (p->cr[0x40]&1u) && !p->alias_dead; }
static uint8_t model_port_read(void *ctx,uint16_t port)
{
    struct model *p=ctx;marker_before_register();p->port_reads++;
    switch(port){
    case 0x3c3:return p->vga_enable;case 0x3cc:return p->misc;
    case 0x3c4:return p->seq_index;case 0x3c5:return p->seq[p->seq_index];
    case 0x3d4:case 0x3b4:return p->cr_index;case 0x3d5:case 0x3b5:return chip_cr_read(p,p->cr_index);
    case 0x3ce:return p->gi;case 0x3cf:return p->gi<9?p->gc[p->gi]:0;
    case 0x3da:case 0x3ba:p->attr_flip=false;p->seq[255]^=9;return p->seq[255];
    case 0x3c0:return p->ai;case 0x3c1:return (p->ai&31)<21?p->attr[p->ai&31]:0;
    case 0x3c6:return 255;case 0x3c8:return (uint8_t)(p->dac_at/3);case 0x3c9:return p->dac[p->dac_at++%768];
    default:return 0;
    }
}
static void model_port_write(void *ctx,uint16_t port,uint8_t value)
{
    struct model *p=ctx;marker_before_register();p->port_writes++;
    switch(port){
    case 0x3c3:p->vga_enable=value;break;case 0x3c2:p->misc=value;break;
    case 0x3c4:p->seq_index=value;break;case 0x3c5:if(!(p->seq_index==0x26 && p->pipe_locked))p->seq[p->seq_index]=value;break;
    case 0x3d4:case 0x3b4:p->cr_index=value;break;case 0x3d5:case 0x3b5:chip_cr_write(p,p->cr_index,value);break;
    case 0x3ce:p->gi=value;break;case 0x3cf:if(p->gi<9)p->gc[p->gi]=value;break;
    case 0x3c0:if(!p->attr_flip)p->ai=value;else if((p->ai&31)<21)p->attr[p->ai&31]=value;p->attr_flip=!p->attr_flip;break;
    case 0x3c7:case 0x3c8:p->dac_at=(unsigned)value*3;break;case 0x3c9:p->dac[p->dac_at++%768]=value;break;
    }
}
static __attribute__((unused)) uint8_t test_inb(uint16_t port) { return model_port_read(&m,port); }
static __attribute__((unused)) void test_outb(uint16_t port,uint8_t value) { model_port_write(&m,port,value); }
static __attribute__((unused)) uint64_t model_now(void *ctx)
{
    struct model *p=ctx;
    if (!p->frozen && !p->exact_clock) p->us+=100;
    model_progress(p);
    return p->frozen ? 0 : p->us;
}
static __attribute__((unused)) int model_delay(void *ctx,uint32_t us)
{
    struct model *p=ctx; p->delays++;
    if (initializing) { marker_before_register(); if (probing) CHECK(!fbdev_console_begin()); }
    if (p->delay_failed) return -EFAULT;
    p->us+=us;
    model_progress(p);
    if (p->reset_phase==1) p->reset_set_us+=us;
    else if (p->reset_phase==2) p->reset_clear_us+=us;
    return 0;
}
static uint8_t model_read8(void *ctx,uint32_t offset)
{ struct model *p=ctx;return ((uint8_t *)p->reg)[offset]; }
static void model_write8(void *ctx,uint32_t offset,uint8_t value)
{ struct model *p=ctx;((uint8_t *)p->reg)[offset]=value; }
static __attribute__((unused)) void model_drain(void *ctx)
{
    /* A new synchronized transaction may read immediately; pacing applies
     * only between busy reads within one wait. */
    struct model *p=ctx;
    p->last_status_busy=false;
    if (p->recover_on_final && engine.quarantined) { p->stuck=false; p->busy=0; }
    framebuffer_write_drain();
}
static __attribute__((unused)) void model_fault(void *ctx)
{
    ((struct model *)ctx)->fault_count++;
    if (initializing || ((struct model *)ctx)->production_fault) hw_fault(NULL);
}
/* fx-q3cpu round 7: savage_shadow_test.c's status writer wraps model_write
 * for the boot path too (init_with_io through boot_init). */
static void (*model_write_hook)(void *,uint32_t,uint32_t);
static __attribute__((unused)) struct savage_io model_io(void)
{
    return (struct savage_io){&m,model_read,model_write_hook ? model_write_hook : model_write,
        model_now,model_delay,model_drain,model_fault,model_read8,model_write8,model_port_read,model_port_write,model_read16,model_write16,
        NULL, NULL};   /* plain status load, per-word PIO model */
}
const struct accel_ops *boot_init(const struct fb_device *d, struct vfs *vfs)
{ CHECK(marker_thread_running); boot_calls++; struct savage_io io=model_io(); return init_with_io(d,vfs,&io); }
static uint8_t *storage;
static unsigned log_matches(const char *part);
static __attribute__((unused)) void prepare(unsigned bpp)
{
    memset(&m,0,sizeof(m)); memset(&test_engine,0,sizeof(test_engine));
    g_cpu_tsc=false; g_tsc_per_ms=0; accel_log_cost=NULL; marker_cost_us=0;
    m.cr[0x66]=1;
    m.cr[0x50]=bpp==8?0:bpp==16?0x10:0x30;
    m.misc=1;m.vga_enable=1;m.attr[16]=0x41;
    initialized=true; changing=power_stopped=false; accel_initializing=false; drawing=0; console_rows=8; /* new boot */
    g_boot.flags=0; g_boot.display.vram_bytes=8u*1024*1024; memset(g_boot.options,0,sizeof(g_boot.options)); acceleration=NULL;
    device=(struct fb_device){.width=96,.height=64,.pitch=128*(bpp/8),.size=64*128*(bpp/8),
        .phys=0xe0000000,.bpp=bpp,.red_size=bpp==8 ? 3 : bpp==16 ? 5 : 8,.red_pos=bpp==8 ? 5 : bpp==16 ? 11 : 16,
        .green_size=bpp==8 ? 3 : bpp==16 ? 6 : 8,.green_pos=bpp==8 ? 2 : bpp==16 ? 5 : 8,.blue_size=bpp==8 ? 2 : bpp==16 ? 5 : 8,
        .present=true,.handle=0,.generation=42};
    storage=malloc(device.size+32); CHECK(storage!=NULL);
    memset(storage,0xa5,device.size+32); device.mapped=storage+16;
    reservation=(struct resource){.type=RES_MMIO,.start=device.phys,.end=device.phys+device.size,
        .owner="fbdev",.state=RS_ACTIVE,.generation=42};
    struct savage_io io=model_io();
    int start_result=savage2d_start(&test_engine,&io,&device,true,m.cursor_page,0x100000);
    if (start_result) fprintf(stderr,"savage start bpp=%u error=%d reason=%s\n",bpp,start_result,test_engine.reason);
    CHECK(!start_result);
    m.ddx_reprogramming=false;
    acceleration=&test_engine.ops;
}
static __attribute__((unused)) void finish(void)
{
    for (unsigned i=0;i<16;i++) CHECK(storage[i]==0xa5 && storage[16+device.size+i]==0xa5);
    for (unsigned y=0;y<device.height;y++) for (unsigned x=device.width*(device.bpp/8);x<device.pitch;x++)
        CHECK(device.mapped[y*device.pitch+x]==0xa5);
    free(storage); acceleration=NULL;
}
static __attribute__((unused)) struct ciuki_accel_request request(unsigned op)
{ return (struct ciuki_accel_request){.size=sizeof(struct ciuki_accel_request),.operation=op,.generation=42}; }
static __attribute__((unused)) unsigned log_matches(const char *part)
{
    unsigned found=0;
    for (unsigned i=0;i<accel_count && i<ACCEL_LOG_CAP;i++) if (strstr(accel_log[i],part)) found++;
    return found;
}
static __attribute__((unused)) void boot_fixture_mode(bool retain_marker, unsigned bpp)
{
    /* Allocate the actual framebuffer, but make initialization entirely late. */
    prepare(bpp); acceleration=NULL;
    memset(&m,0,sizeof(m)); m.cr[0x66]=1;m.cr[0x50]=bpp==16?0x10:0x30;m.misc=1;m.vga_enable=1;m.attr[16]=0x41;
    engine=(struct savage2d){0}; attempt_blocked=false; reg_claim=cursor_claim=port_claim=offscreen_claim=cob_claim=-1;
    cursor_mapping=NULL;offscreen_first_row=offscreen_end_row=0;
    activated=false;recoveries=0;recover_pending=false;display_resets=0;
    memset(&summary_state,0,sizeof(summary_state));
    registers=NULL; register_window=cursor_window=NULL; accel_vfs=NULL; accel_queued=false; accel_blocked=false;
    memset(native_count,0,sizeof(native_count)); memset(software_count,0,sizeof(software_count));
    binding_allowed=true; binding_claims=0; binding_pci_count=1;
    binding_port_conflict=false; memset(binding_resources,0,sizeof(binding_resources));
    binding_fail_activate=binding_fail_claim=binding_fail_release=0;
    memset(binding_successor,0,sizeof(binding_successor));
    binding_gpu=(struct pci_func){.class_code=3,.vendor=0x5333,.device=0x8c2e,.command=3,
        .bar={0xe1000000,device.phys}};
    settings_volume=(struct fat_volume){.mounted=true};
    memset(&settings_vfs,0,sizeof(settings_vfs)); settings_vfs.volumes[2]=&settings_volume;
    marker_commits=marker_fault=0; marker_error=clear_error=false;
    activation_marker_commits=1;
    if (!retain_marker) { disk_size=0; marker_exists=false; memset(disk_marker,0,sizeof(disk_marker)); }
    CHECK(!table_open && !marker_open);
    g_boot.display.tag=CBI_DISPLAY_TAG;
    normal_yields=device_work_requests=0; g_boot.flags=CBI_F_VERBOSE; step_count=accel_count=0;
    attempt_in_progress=false; marker_key_valid=marker_retained=false; init_interleave=NULL;
    /* fx-q3cpu round 8: a new boot of the area's attempt (its file is kept
     * on disk: a case sets or clears it). */
    memset(&area_attempt,0,sizeof(area_attempt)); area_retained_logged=false;
    area_marker.open=area_marker.write_error=false; area_marker.commits=0;
    accel_marker_task=NULL; accel_marker_request=ACCEL_MARKER_IDLE;
    fail_marker_worker=false; marker_worker_creates=marker_worker_starts=0;
}
static __attribute__((unused)) void boot_fixture_accel(bool retain_marker) { boot_fixture_mode(retain_marker,32); }
static __attribute__((unused)) void run_accel_init(void)
{
    CHECK(accel_marker_request==ACCEL_MARKER_BEGIN);
    marker_thread_step();
    if (accel_marker_request==ACCEL_MARKER_INIT) {
        CHECK(disk_size==14 && marker_commits==1 && !table_open && !marker_open);
        marker_thread_step();
        CHECK(accel_marker_request==((acceleration && !engine.quarantined) ? ACCEL_MARKER_CLEAR : ACCEL_MARKER_STATUS));
        marker_thread_step();
    }
    CHECK(!accel_queued && !table_open && !marker_open && !locks && !accel_marker_pending(NULL));
    CHECK(!device_work_requests);
    if(!acceleration){for(unsigned i=0;i<accel_count && i<ACCEL_LOG_CAP;i++)fprintf(stderr,"%s\n",accel_log[i]);}
}
static __attribute__((unused)) void software_desktop(void)
{
    CHECK(fbdev_get()->present);
    struct fb_rect r={16,16,10,10}; unsigned packets=m.packets;
    CHECK(!fbdev_fill(&r,0x123456));
    uint8_t expected[4]; reference_pixel(&device,expected,0x123456);
    CHECK(!memcmp(device.mapped+16*device.pitch+16*4,expected,4));
    if (!acceleration) {
        CHECK(m.packets==packets);
        struct ciuki_accel_request q=request(CIUKI_ACCEL_QUERY);
        CHECK(fbdev_accel_request(&q)==0);
    }
}
static __attribute__((unused)) void t23_fixture(unsigned bpp, uint32_t before)
{
    boot_fixture_mode(false,bpp);
    free(storage);
    device.width=1024; device.height=768; device.pitch=1024*(bpp/8);
    device.size=device.height*device.pitch; reservation.end=device.phys+device.size; device.mode_id=bpp==32 ? 0x118 : 0x117;
    storage=malloc(device.size+32); CHECK(storage!=NULL);
    memset(storage,0xa5,device.size+32); device.mapped=storage+16;
    /* Firmware state recorded on the T23 (b453bc92 serial): CR50=30,
     * CR66 engine enabled, MM48C18=8, status 07e00000, event tag 0. */
    m.cr[0x66]=0x89; m.cr[0x50]=0x30; m.misc=0xef; m.vga_enable=1;
    m.reg[BCI_CONTROL/4]=8; m.status_value=0x07e00000;
    m.exact_clock=m.strict_window=m.first_rect_8bpp=true;
    memcpy(device.mapped+device.size-bpp/8,&before,bpp/8);
}
static __attribute__((unused)) void save_probe_block(uint32_t *out)
{ for (unsigned i=0;i<PROBE_PIXELS;i++) out[i]=probe_read(&device,i); }
static __attribute__((unused)) bool probe_block_equals(const uint32_t *saved)
{
    for (unsigned i=0;i<PROBE_PIXELS;i++) if (probe_read(&device,i)!=saved[i]) return false;
    return true;
}
static uint8_t *service_storage;
static unsigned preempt_calls __attribute__((unused)),preempt_change_refusals;
static bool queue_fixture;
void kpreempt_point(void) {}
void console_framebuffer_revoke(void) {}
void console_framebuffer_changed(const struct fb_device *fb) {CHECK(fb!=NULL);}
void grants_display_yield(void)
{
    preempt_calls++;CHECK(!locks && drawing==PRESENT_BUSY && accel_inflight);
    if(!queue_fixture && fbdev_change_begin()==-EBUSY)preempt_change_refusals++;
}
static __attribute__((unused)) void service_prepare(unsigned bpp, unsigned vram_rows, unsigned first)
{
    prepare(bpp); free(storage);
    service_storage=malloc((size_t)device.pitch*vram_rows+32); CHECK(service_storage!=NULL);
    memset(service_storage,0xa5,(size_t)device.pitch*vram_rows+32);
    storage=service_storage; device.mapped=storage+16;
    test_engine.rows=vram_rows; test_engine.offscreen_first=first; m.vram_rows=vram_rows;
    preempt_calls=preempt_change_refusals=0; accel_count=0;
}
static __attribute__((unused)) void service_finish(unsigned vram_rows)
{
    for (unsigned i=0;i<16;i++) CHECK(storage[i]==0xa5 && storage[16+(size_t)device.pitch*vram_rows+i]==0xa5);
    free(storage); storage=NULL; acceleration=NULL;
}
static __attribute__((unused)) uint32_t *xrgb_rows(unsigned w, unsigned h, uint32_t seed)
{
    uint32_t *rows=malloc((size_t)w*h*4); CHECK(rows!=NULL);
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) rows[y*w+x]=0xff000000u|((seed+x*2654435761u+y*40503u)&0xffffffu);
    return rows;
}
static __attribute__((unused)) bool pixel_is(unsigned x, unsigned y, uint32_t rgb)
{
    uint8_t want[4]; reference_pixel(&device,want,rgb);
    return !memcmp(device.mapped+y*device.pitch+x*(device.bpp/8),want,device.bpp/8);
}
static __attribute__((unused)) uint64_t log_number(const char *line,const char *field)
{
    const char *at=strstr(line,field); CHECK(at!=NULL);
    return at ? strtoull(at+strlen(field),NULL,10) : 0;
}

/* fx-gq3b: the pause hook of a sliced request between two slices. */
static int held_pause(void *arg) { (void)arg; return 0; }
/* fx-modeset: platform.c's answer (weak: the fixtures that also link
 * platform.c keep its definition): a published native lease of the Savage
 * provider shows `f` and its end restores the desktop with its LeaveVT. */
static bool lease_restores_fixture;
__attribute__((weak)) bool savage_display_lease_restores(const struct fb_device *f)
{ return lease_restores_fixture && f==&device; }
/* fx-modeset round 3 (N1): the stop as fbdev.c change_admit runs it, with
 * fbdev_change_stopping true on this task (fbdev.c is part of this unit);
 * acceleration->stop alone is any other stop (a power stop, a recovery or a
 * diagnostic), which never hands over. modeset_round3 drives the real
 * fbdev_change_begin, fbdev_change_recover_begin and fbdev_power_stop. */
static int admission_stop(void)
{
    mode_stop=true; mode_stop_task=g_current;
    int e=acceleration->stop(acceleration->ctx);
    mode_stop=false; mode_stop_task=0;
    return e;
}
/* The owner's stop on such a lease scanout: idle proof, cursor hidden, no
 * LeaveVT of its own (no SavageGEReset: the model has CR66 bit 0 set, so a
 * LeaveVT waits 40.1 ms of model time); without it, the LeaveVT as before. */
static void modeset_owner_stop(unsigned bpp)
{
    for (unsigned handover=0;handover<2;handover++) {
        prepare(bpp);
        struct savage2d *s=acceleration->ctx;
        struct fb_rect r={2,3,4,2};
        CHECK(!acceleration->fill_rect(acceleration->ctx,&r,0x1234));            /* touched */
        struct accel_cursor cursor={.mask={0x80000000},.image={0x80000000},.foreground=0xffffff};
        CHECK(!acceleration->cursor_set(acceleration->ctx,&cursor));
        CHECK(!acceleration->cursor_show(acceleration->ctx,true) && (m.cr[0x45]&1));
        CHECK(m.cr[0x66]&1);
        lease_restores_fixture=handover!=0;
        unsigned logged=log_matches("[accel] savage stop leave_vt=provider");
        uint64_t before=m.us;
        CHECK(!admission_stop());
        uint64_t waited=m.us-before;
        CHECK(!s->ddx && !s->active && !s->touched);
        CHECK(!(m.cr[0x45]&1));                                                  /* cursor off either way */
        if (handover) CHECK(waited<40000 && log_matches("[accel] savage stop leave_vt=provider")==logged+1);
        else CHECK(waited>=40100 && log_matches("[accel] savage stop leave_vt=provider")==logged);
        printf("fx-modeset owner stop at %u bpp handover=%u model_us=%llu\n",bpp,handover,(unsigned long long)waited);
        /* round 2 (F4): a handover owes the next attach a reset until the
         * provider's LeaveVT is confirmed. */
        CHECK(handover_reset_owed==(handover!=0));
        savage2d_lease_end(0); CHECK(!handover_reset_owed);
        lease_restores_fixture=false;
        finish();
    }
    /* Another scanout than the lease's: the LeaveVT stays. */
    prepare(bpp);
    struct fb_rect r={2,3,4,2};
    CHECK(!acceleration->fill_rect(acceleration->ctx,&r,0x1234));
    struct fb_device other=device; struct savage2d *s=acceleration->ctx; s->fb=&other;
    lease_restores_fixture=true;
    uint64_t before=m.us;
    CHECK(!admission_stop() && m.us-before>=40100);
    lease_restores_fixture=false;
    finish();
}
/* fx-modeset round 2 (review of e91ea99fc). The provider's answer is the
 * fixture (true: an open return on this scanout); the owner's own gates and
 * fallbacks are what these cases show. */
static uint64_t modeset_stop(bool *ok)
{
    uint64_t before=m.us;
    *ok=!admission_stop();
    return m.us-before;
}
static void modeset_round2(unsigned bpp)
{
    /* F1: an engine that is quarantined, owes a fault, or whose render3d
     * faulted or hung is stopped by a recovery (fbdev_accel_recover after
     * savage2d_render3d_fault, batch_recovery): its reset is its own
     * LeaveVT, even while the provider would restore. */
    static const char *const gate[]={"quarantined","fault_owed","render3d_fault","render3d_hang"};
    for (unsigned g=0;g<4;g++) {
        prepare(bpp);
        struct savage2d *s=acceleration->ctx;
        struct fb_rect r={2,3,4,2};
        CHECK(!acceleration->fill_rect(acceleration->ctx,&r,0x1234));
        if (g==0) s->quarantined=true;
        else if (g==1) s->fault_owed=true;
        else if (g==2) s->render3d_fault=true;
        else s->render3d_hang=true;
        lease_restores_fixture=true;
        CHECK(!lease_handover(s,true));
        unsigned logged=log_matches("[accel] savage stop leave_vt=provider");
        bool ok; uint64_t waited=modeset_stop(&ok);
        CHECK(log_matches("[accel] savage stop leave_vt=provider")==logged && !handover_reset_owed);
        if (ok) CHECK(waited>=40100 && !s->ddx);   /* the DDX's own LeaveVT (SavageGEReset) */
        printf("fx-modeset round 2 F1 at %u bpp: %s stop=%s model_us=%llu leave_vt=%s\n",bpp,gate[g],ok?"ok":"refused",
               (unsigned long long)waited,ok?"own":"-");
        lease_restores_fixture=false;
        if (s->ddx) { s->quarantined=s->fault_owed=s->render3d_fault=s->render3d_hang=false; (void)savage_ddx_close(s->ddx); s->ddx=NULL; }
        finish();
    }
    /* The display reset's and the diagnostic's stops never hand over. */
    {
        prepare(bpp);
        struct savage2d *s=acceleration->ctx;
        struct fb_rect r={2,3,4,2};
        CHECK(!acceleration->fill_rect(acceleration->ctx,&r,0x1234));
        lease_restores_fixture=true;
        uint64_t before=m.us;
        CHECK(!stop_engine_as(s,false) && m.us-before>=40100 && !handover_reset_owed);
        lease_restores_fixture=false;
        finish();
    }
    /* F3/F6: the hide or the unmap fails. A refusal (a DDX error held while
     * ACTIVE) or a hide error leaves the DDX's own LeaveVT, which restores
     * and resets; a partial unmap (the DDX unmapped, its release failed)
     * cannot restore, so the provider's LeaveVT stays the restore and the
     * next attach owes the reset. None is logged as upstream_leave_vt. */
    for (unsigned f=0;f<3;f++) {
        prepare(bpp);
        struct savage2d *s=acceleration->ctx;
        struct fb_rect r={2,3,4,2};
        CHECK(!acceleration->fill_rect(acceleration->ctx,&r,0x1234));
        lease_restores_fixture=true;
        if (f==0) modeset_quiesce_fault=-EIO;
        else modeset_commit_fault=(int)f;
        unsigned failed=log_matches("[accel] savage stop handover=failed");
        unsigned provider=log_matches("[accel] savage stop leave_vt=provider");
        bool ok; uint64_t waited=modeset_stop(&ok);
        modeset_quiesce_fault=0; modeset_commit_fault=0; lease_restores_fixture=false;
        CHECK(ok && !s->ddx && !s->active);
        CHECK(log_matches("[accel] savage stop handover=failed")==failed+1);
        CHECK(log_matches("[accel] savage stop leave_vt=provider")==provider);
        const char *want=f==0 ? "step=quiesce" : "step=unmap";
        const char *fallback=f==2 ? "fallback=unmap result=0" : "fallback=leave_vt result=0";
        bool seen=false;
        for (unsigned i=0;i<accel_count && i<ACCEL_LOG_CAP;i++)
            if (strstr(accel_log[i],"handover=failed") && strstr(accel_log[i],want) && strstr(accel_log[i],fallback)) seen=true;
        CHECK(seen);
        if (f<2) CHECK(waited>=40100 && !handover_reset_owed && !strcmp(stop_leave_vt,"own"));
        else CHECK(waited<40000 && handover_reset_owed && !strcmp(stop_leave_vt,"provider"));
        printf("fx-modeset round 2 F3 at %u bpp: %s %s model_us=%llu reset_owed=%u\n",bpp,want,fallback,
               (unsigned long long)waited,(unsigned)handover_reset_owed);
        savage2d_lease_end(0); CHECK(!handover_reset_owed);
        finish();
    }
    /* F4: the provider's LeaveVT failed after a handover (its firmware
     * restore gave the desktop back): the next attach runs upstream
     * EnterVT's SavageGEReset before SavageInitialize2DEngine, once. */
    {
        prepare(bpp);
        struct fb_rect r={2,3,4,2};
        CHECK(!acceleration->fill_rect(acceleration->ctx,&r,0x1234));
        lease_restores_fixture=true;
        bool ok; (void)modeset_stop(&ok); lease_restores_fixture=false;
        CHECK(ok && handover_reset_owed);
        unsigned owed=log_matches("[accel] savage handover reset=owed reason=provider_leave_vt error=-14");
        savage2d_lease_end(-14);
        CHECK(handover_reset_owed && log_matches("[accel] savage handover reset=owed reason=provider_leave_vt error=-14")==owed+1);
        finish();
        unsigned resets=log_matches("[accel] savage attach-reset reason=handover error=0");
        prepare(bpp);
        uint64_t with_reset=m.us;             /* prepare starts the model clock at 0 */
        CHECK(!handover_reset_owed && log_matches("[accel] savage attach-reset reason=handover error=0")==resets+1);
        CHECK(!(m.cr[0x66]&2));               /* the reset pulse ended */
        CHECK(!acceleration->fill_rect(acceleration->ctx,&r,0x4321));   /* the engine draws after the reset */
        finish();
        /* Confirmed (or no handover): the next attach does not reset. */
        prepare(bpp);
        uint64_t plain=m.us;
        CHECK(log_matches("[accel] savage attach-reset reason=handover")==resets+1);
        /* SavageGEReset: 10 ms, then a 10+10 ms pulse and 10 ms settle. */
        CHECK(with_reset>=plain+40000);
        printf("fx-modeset round 2 F4 at %u bpp: activation after a failed provider LeaveVT model_us=%llu, plain activation model_us=%llu\n",
               bpp,(unsigned long long)with_reset,(unsigned long long)plain);
        finish();
    }
    puts("PASS fx-modeset round 2 Savage owner: no handover for a quarantined/faulted/render3d-faulted or hung engine, the display reset or a diagnostic (F1); a failed hide or unmap falls back to its own LeaveVT with its own record (F3, F6); a failed provider LeaveVT makes the next attach reset the engine once (F4)");
}
/* fx-modeset round 3 (review 2 of 590e8bd11), through the real fbdev.c entry
 * points. The provider's answer is still the fixture (an open return on
 * this scanout); the end-to-end case with the real provider is
 * savage_platform_test.c modeset_round3. */
static void modeset_round3(unsigned bpp)
{
    /* N1: a restart's fbdev_power_stop while a return's window is open
     * keeps the DDX's own LeaveVT (SavageGEReset before the video POST),
     * and so do a recovery's admission (fbdev_change_recover_begin) and a
     * bare stop. */
    for (unsigned how=0;how<3;how++) {
        prepare(bpp);
        struct savage2d *s=acceleration->ctx;
        struct fb_rect r={2,3,4,2};
        CHECK(!acceleration->fill_rect(acceleration->ctx,&r,0x1234));
        lease_restores_fixture=true;
        unsigned provider=log_matches("[accel] savage stop leave_vt=provider");
        uint64_t before=m.us;
        int e=how==0 ? fbdev_power_stop(2000) : how==1 ? fbdev_change_recover_begin() : acceleration->stop(acceleration->ctx);
        uint64_t waited=m.us-before;
        lease_restores_fixture=false;
        CHECK(!s->ddx && !s->active && !handover_reset_owed && !fbdev_change_stopping());
        CHECK(log_matches("[accel] savage stop leave_vt=provider")==provider && !strcmp(stop_leave_vt,"own"));
        CHECK(waited>=40100);                                           /* the DDX's own SavageGEReset */
        if (how==0) CHECK(!e && !acceleration && changing);
        if (how==1) CHECK(e==-ENOMEM && !acceleration && !changing);    /* the fixture has no change window */
        printf("fx-modeset round 3 N1 at %u bpp: %s during an open return result=%d leave_vt=own model_us=%llu\n",bpp,
               how==0 ? "fbdev_power_stop" : how==1 ? "fbdev_change_recover_begin" : "a bare stop",e,(unsigned long long)waited);
        render3d_shutdown=false; changing=power_stopped=false; acceleration=&s->ops; /* the next case is a new boot */
        finish();
    }
    /* N4: the return's own admission (the real fbdev_change_begin) hands
     * over; that admission then fails after the stop (no change window:
     * -ENOMEM, as an allocation, scanout_revoke or registry_quiesce failure
     * would), so no provider end runs. The debt stays, and the owner's next
     * activation on the lease resets the engine first, once. */
    {
        prepare(bpp);
        struct savage2d *s=acceleration->ctx;
        struct fb_rect r={2,3,4,2};
        CHECK(!acceleration->fill_rect(acceleration->ctx,&r,0x1234));
        lease_restores_fixture=true;
        unsigned provider=log_matches("[accel] savage stop leave_vt=provider");
        uint64_t before=m.us;
        int e=fbdev_change_begin();
        uint64_t waited=m.us-before;
        lease_restores_fixture=false;
        CHECK(e==-ENOMEM && !acceleration && !changing && !fbdev_change_stopping());
        CHECK(!s->ddx && !s->active && handover_reset_owed && !strcmp(stop_leave_vt,"provider"));
        CHECK(log_matches("[accel] savage stop leave_vt=provider")==provider+1 && waited<40000);
        finish();
        unsigned resets=log_matches("[accel] savage attach-reset reason=handover error=0");
        prepare(bpp);                                                   /* the next activation on the lease */
        uint64_t with_reset=m.us;
        CHECK(!handover_reset_owed && log_matches("[accel] savage attach-reset reason=handover error=0")==resets+1);
        CHECK(!acceleration->fill_rect(acceleration->ctx,&r,0x4321));
        finish();
        prepare(bpp);
        CHECK(log_matches("[accel] savage attach-reset reason=handover")==resets+1 && with_reset>=m.us+40000);
        printf("fx-modeset round 3 N4 at %u bpp: handover in fbdev_change_begin model_us=%llu, failed admission (%d), next activation resets model_us=%llu\n",
               bpp,(unsigned long long)waited,e,(unsigned long long)with_reset);
        finish();
    }
    /* N3: the F3 fallback's own LeaveVT fails: the stop's failure is
     * recorded as upstream_leave_vt (the LeaveVT failed), not
     * upstream_unmap. */
    {
        prepare(bpp);
        struct savage2d *s=acceleration->ctx;
        struct fb_rect r={2,3,4,2};
        CHECK(!acceleration->fill_rect(acceleration->ctx,&r,0x1234));
        lease_restores_fixture=true; modeset_quiesce_fault=-EIO;
        m.delay_failed=true;                                             /* the fallback LeaveVT's SavageGEReset wait fails */
        unsigned failed=log_matches("[accel] savage stop handover=failed step=quiesce");
        s->reason=NULL;
        int e=admission_stop();
        m.delay_failed=false; modeset_quiesce_fault=0; lease_restores_fixture=false;
        CHECK(e && log_matches("[accel] savage stop handover=failed step=quiesce")==failed+1);
        bool seen=false;
        for (unsigned i=0;i<accel_count && i<ACCEL_LOG_CAP;i++)
            if (strstr(accel_log[i],"handover=failed step=quiesce") && strstr(accel_log[i],"fallback=leave_vt") && !strstr(accel_log[i],"result=0")) seen=true;
        CHECK(seen && s->reason && !strcmp(s->reason,"upstream_leave_vt"));
        printf("fx-modeset round 3 N3 at %u bpp: failed fallback LeaveVT stop=%d reason=%s\n",bpp,e,s->reason ? s->reason : "-");
        if (s->ddx) { s->quarantined=false; (void)savage_ddx_close(s->ddx); s->ddx=NULL; }
        finish();
    }
}
/* fx-followups7 (q3dm17 F1): the owner's clock with a calibrated TSC. owner.c
 * hw_now caches a multiply-and-shift scale (ciuki/tsc_scale.h) of the boot
 * calibration lazily; every other case here forces the TSC off, so the
 * lazy cache (compare, publish, steady path, fallback) ran in no host test.
 * The reference is the exact formula the clock used before fx-q3dm17,
 * cycles / per_ms * 1000 + cycles % per_ms * 1000 / per_ms (floor); the
 * header's bound is |scaled - exact| <= 1 + exact * 2^-32. */
static __attribute__((unused)) uint64_t hw_exact_us(uint64_t cycles, uint64_t per_ms)
{ return cycles / per_ms * 1000 + cycles % per_ms * 1000 / per_ms; }
static __attribute__((unused)) void hw_clock_check(uint64_t cycles, uint64_t per_ms)
{
    tsc_override_cycles=cycles;
    const uint64_t got=hw_now(0), exact=hw_exact_us(cycles,per_ms);
    const uint64_t bound=1+(exact>>32);
    CHECK(got<=exact+bound && got+bound>=exact);
}
static __attribute__((unused)) void hw_clock_case(void)
{
    const uint64_t t23=1130000;   /* the T23's Pentium III-M, 1.13 GHz (per_ms, kHz) */
    const bool saved_tsc=g_cpu_tsc; const uint64_t saved_per_ms=g_tsc_per_ms, saved_ticks=g_ticks;
    struct tsc_scale reference;
    CHECK(tsc_scale_init(&reference,t23) && reference.mult==3892076558u && reference.shift==42);
    memset(&hw_scale,0,sizeof(hw_scale));
    tsc_override=true; g_cpu_tsc=true; g_tsc_per_ms=t23;
    /* the first call computes and publishes the scale, and returns the
     * scaled value; per_ms is published after mult and shift */
    tsc_override_cycles=0; CHECK(hw_now(0)==0);
    CHECK(hw_scale.per_ms==t23 && hw_scale.mult==reference.mult && hw_scale.shift==reference.shift);
    /* readings across the first call and the steady path: boot, 1 us, a
     * millisecond, a second, a minute, an hour, a day, a year of uptime */
    static const uint64_t readings[]={1,999,1130,1129999,1130000,113000000ull,1130000000ull,67800000000ull,
        4068000000000ull,97632000000000ull,35635680000000000ull,0x7fffffffffffffffull,UINT64_MAX};
    uint64_t last=0;
    for (unsigned i=0;i<sizeof(readings)/sizeof(*readings);i++) {
        hw_clock_check(readings[i],t23);
        const uint64_t at=hw_now(0); CHECK(at>=last); last=at;   /* nondecreasing */
    }
    /* the very first reading of a fresh cache is the exact value too */
    memset(&hw_scale,0,sizeof(hw_scale));
    hw_clock_check(4068000000000ull,t23); CHECK(hw_scale.per_ms==t23);
    /* the steady path uses the cached pair: a zeroed multiplier reads zero
     * (nothing recomputed from per_ms), then it is restored */
    const uint32_t mult=hw_scale.mult; hw_scale.mult=0;
    tsc_override_cycles=4068000000000ull; CHECK(hw_now(0)==0);
    hw_scale.mult=mult;
    hw_clock_check(4068000000000ull,t23);
    /* a different calibration is recomputed (the cache keys on per_ms) */
    g_tsc_per_ms=2000000; hw_clock_check(7200000000000ull,2000000);
    CHECK(hw_scale.per_ms==2000000 && hw_scale.mult!=reference.mult);
    /* a calibration below 1 MHz has no scale: the exact division, nothing cached */
    memset(&hw_scale,0,sizeof(hw_scale)); g_tsc_per_ms=999;
    tsc_override_cycles=1234567890123ull; CHECK(hw_now(0)==hw_exact_us(1234567890123ull,999));
    tsc_override_cycles=999; CHECK(hw_now(0)==1000 && !hw_scale.per_ms && !hw_scale.mult);
    /* before calibration, or without a TSC: the tick clock, as before */
    g_tsc_per_ms=0; g_ticks=77; CHECK(hw_now(0)==77000);
    g_tsc_per_ms=t23; g_cpu_tsc=false; g_ticks=91; CHECK(hw_now(0)==91000);
    tsc_override=false; g_cpu_tsc=saved_tsc; g_tsc_per_ms=saved_per_ms; g_ticks=saved_ticks;
    memset(&hw_scale,0,sizeof(hw_scale));
}
int main(void)
{
    CHECK(!framebuffer_regression_main());
    hw_clock_case();
    {
        /* Real owner activation -> imported XAA/EXA packets at indexed
         * depth. Native values are palette indices, never RGB colours. */
        service_prepare(8,512,96);
        CHECK(!savage_ddx_set_rows(test_engine.ddx,512));
        CHECK(!acceleration->verify_write(acceleration->ctx));
        CHECK(test_engine.write_state==1 && test_engine.offscreen_ok);
        struct fb_rect fill={7,100,13,3};
        CHECK(!acceleration->fill_rect(acceleration->ctx,&fill,0xe7));
        for (unsigned y=100;y<103;y++) for (unsigned x=7;x<20;x++)
            CHECK(device.mapped[y*device.pitch+x]==0xe7);
        CHECK(!acceleration->copy_rect(acceleration->ctx,&fill,9,101));
        for (unsigned y=101;y<104;y++) for (unsigned x=9;x<22;x++)
            CHECK(device.mapped[y*device.pitch+x]==0xe7);
        uint8_t rows[15]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
        struct fb_rect upload={3,110,5,3};
        CHECK(!acceleration->write_rect(acceleration->ctx,&upload,&upload,rows,5));
        for (unsigned y=0;y<3;y++)
            CHECK(!memcmp(device.mapped+(110+y)*device.pitch+3,rows+y*5,5));
        test_engine.offscreen_ok=true;
        CHECK(!acceleration->flip(acceleration->ctx,128,true));
        CHECK(test_engine.scanout_row==128);
        CHECK(!acceleration->flip(acceleration->ctx,0,true));
        CHECK(!test_engine.scanout_row);
        struct fb_rect denied={0,511,1,2};
        CHECK(acceleration->fill_rect(acceleration->ctx,&denied,7)==-EINVAL);
        CHECK(!acceleration->stop(acceleration->ctx));
        service_finish(512);
        puts("PASS fx-hlaccel Savage indexed activation: native 8-bpp fill, overlapping copy, odd-pitch upload, hardware flip, bounds and stop");
    }
    {
        /* fx-hlmenu4 round 2 (T23 upd13r boot 151): a write proof taken while
         * the 3D owner held the off-screen rows ("savage write_test result=ok
         * ... offscreen=0 rows=768-768", Half-Life's GL game) carried into the
         * next activation (the menu's 640x480 lease, "savage offscreen
         * first=480 end=2048 claim=1"): verify_write answered from the old
         * proof and offscreen_rows 0 for the whole lease ("present2d primary
         * ... row=0 first=480 end=0"). Each activation proves its own rows;
         * a failed gate stays failed. */
        service_prepare(16,512,96);
        CHECK(!savage_ddx_set_rows(test_engine.ddx,512));
        test_engine.rows=device.height;   /* the rows are the 3D owner's (savage2d_cache_transfer take) */
        CHECK(!savage_ddx_set_rows(test_engine.ddx,test_engine.rows));
        CHECK(!acceleration->verify_write(acceleration->ctx));
        CHECK(test_engine.write_state==1 && !test_engine.offscreen_ok);
        uint32_t first=0;
        CHECK(!acceleration->offscreen(acceleration->ctx,&first));
        CHECK(!acceleration->stop(acceleration->ctx));
        struct savage_io io=model_io();
        CHECK(!savage2d_start(&test_engine,&io,&device,true,m.cursor_page,0x100000));
        m.ddx_reprogramming=false; acceleration=&test_engine.ops;
        test_engine.rows=512; test_engine.offscreen_first=96;   /* init_with_io's claim of the new layout's rows */
        CHECK(!savage_ddx_set_rows(test_engine.ddx,512));
        CHECK(!test_engine.write_state && !test_engine.offscreen_ok);
        CHECK(!acceleration->offscreen(acceleration->ctx,&first));   /* unproven until the proof runs */
        /* fx-hlmenu4 round 4 (review F6): the proof's 4x2 off-screen block
         * (0,96) is restored like its visible 8x2 block: on a lease's
         * second page these rows can be the page shown. */
        uint8_t offscreen_before[2][4*2], visible_before[2][8*2];
        for (unsigned y=0;y<2;y++) {
            for (unsigned b=0;b<8;b++) device.mapped[(96+y)*device.pitch+b]=(uint8_t)(0x31+y*16+b*7);
            memcpy(offscreen_before[y],device.mapped+(96+y)*device.pitch,8);
            memcpy(visible_before[y],device.mapped+(device.height-2+y)*device.pitch+(device.width-8)*2,16);
        }
        CHECK(!acceleration->verify_write(acceleration->ctx));
        CHECK(test_engine.write_state==1 && test_engine.offscreen_ok);
        bool offscreen_restored=true, visible_restored=true;
        for (unsigned y=0;y<2;y++) {
            offscreen_restored=offscreen_restored && !memcmp(offscreen_before[y],device.mapped+(96+y)*device.pitch,8);
            visible_restored=visible_restored &&
                !memcmp(visible_before[y],device.mapped+(device.height-2+y)*device.pitch+(device.width-8)*2,16);
        }
        printf("TRACE fx-hlmenu4 round 4 Savage write proof probes: off-screen restored=%d visible restored=%d\n",
               offscreen_restored,visible_restored);
        CHECK(offscreen_restored && visible_restored);
        CHECK(acceleration->offscreen(acceleration->ctx,&first)==512 && first==96);
        CHECK(!acceleration->stop(acceleration->ctx));
        test_engine.write_state=-1;   /* a failed hardware gate */
        CHECK(!savage2d_start(&test_engine,&io,&device,true,m.cursor_page,0x100000));
        m.ddx_reprogramming=false; acceleration=&test_engine.ops;
        test_engine.rows=512; test_engine.offscreen_first=96;
        CHECK(!savage_ddx_set_rows(test_engine.ddx,512));
        CHECK(test_engine.write_state==-1 && acceleration->verify_write(acceleration->ctx)==-ENODEV);
        CHECK(!acceleration->offscreen(acceleration->ctx,&first));
        CHECK(!acceleration->stop(acceleration->ctx));
        service_finish(512);
        puts("PASS fx-hlmenu4 round 2 Savage write proof: each activation proves its own off-screen rows (a proof taken "
             "while the 3D owner held them no longer hides them from the next lease); a failed gate stays failed");
        puts("PASS fx-hlmenu4 round 4 Savage write proof probes: the 4x2 off-screen probe block is written back after the proof, as the visible 8x2 block");
    }
    modeset_owner_stop(16); modeset_owner_stop(32);
    puts("PASS fx-modeset Savage owner stop on a native lease scanout the provider restores: idle, cursor off, unmapped without its own LeaveVT (no 40.1 ms SavageGEReset); any other scanout keeps the LeaveVT");
    modeset_round2(16); modeset_round2(32);
    modeset_round3(16); modeset_round3(32);
    puts("PASS fx-modeset round 3 Savage owner: the handover only in the return's own admission (fbdev_change_begin), never in fbdev_power_stop, a recovery's admission or a bare stop (N1); a failed admission after a handover leaves the reset to the next activation, once (N4); a failed fallback LeaveVT is recorded as upstream_leave_vt (N3)");
    for(unsigned bpp=16;bpp<=32;bpp+=16){
        prepare(bpp);struct fb_rect r={2,3,4,2};
        CHECK(!acceleration->fill_rect(acceleration->ctx,&r,0x12345678));
        unsigned bytes=bpp/8;uint32_t pixel=0;memcpy(&pixel,device.mapped+3*device.pitch+2*bytes,bytes);
        CHECK(pixel==(0x12345678u&(bpp==16?65535u:UINT32_MAX)));
        CHECK(!acceleration->copy_rect(acceleration->ctx,&r,10,12));
        uint32_t copied=0;memcpy(&copied,device.mapped+12*device.pitch+10*bytes,bytes);CHECK(copied==pixel);
        {
            /* fx-deskaccel round 5: CIUKI_CMD_MONO is native (XAA scanline colour
             * expansion) and leaves the scanout equal to swdib_execute of the record;
             * a record reaching past its source bits stays with the software executor. */
            CHECK(acceleration->command_bits(acceleration->ctx)&(1u<<CIUKI_CMD_MONO));
            static uint8_t bits[6*5];
            for (unsigned i=0;i<sizeof(bits);i++) bits[i]=(uint8_t)(i*73u+0x35u);
            struct swdib_target dst={.device=device,.identity=&device,.offset=0,.rights=3,.kind=CIUKI_TARGET_SCANOUT};
            for (unsigned variant=0;variant<2;variant++) {
                struct ciuki_batch_record mono={.opcode=CIUKI_CMD_MONO,.record_bytes=128,.dx=7,.dy=20+(int32_t)variant*8,.dw=33,.dh=5,
                    .sx=variant ? 9 : 3,.sy=0,.sw=46,.sh=5,.stride=6,.data_bytes=4*6+6,.foreground=0x00c08040,
                    .background=0x00102030,.flags=variant ? CIUKI_CMD_TRANSPARENT_BG : 0};
                uint8_t *reference=malloc(device.size); CHECK(reference!=NULL);
                memcpy(reference,device.mapped,device.size);
                struct swdib_target ref=dst; ref.device.mapped=reference; ref.identity=reference;
                struct swdib_command expect={.record=&mono,.dst=&ref,.data=bits};
                CHECK(!swdib_validate(&expect)); swdib_execute(&expect,NULL,NULL);
                struct swdib_command native={.record=&mono,.dst=&dst,.data=bits};
                unsigned rows_before=m.mono_rows;
                CHECK(!acceleration->command(acceleration->ctx,&native));
                CHECK(m.mono_rows==rows_before+5 && !m.mono_active);
                CHECK(!memcmp(reference,device.mapped,device.size));
                free(reference);
            }
            struct ciuki_batch_record past={.opcode=CIUKI_CMD_MONO,.record_bytes=128,.dx=0,.dy=0,.dw=40,.dh=1,.sx=10,.sw=46,.sh=1,
                .stride=6,.data_bytes=6,.foreground=1};
            struct swdib_command refused={.record=&past,.dst=&dst,.data=bits};
            CHECK(acceleration->command(acceleration->ctx,&refused)==-EOPNOTSUPP);
            printf("fx-deskaccel Savage native MONO at %u bpp: XAA scanline colour expansion equals swdib PASS\n",bpp);
        }
        struct accel_cursor cursor={.mask={0x80000000},.image={0x80000000},.foreground=0xffffff};
        CHECK(!acceleration->cursor_set(acceleration->ctx,&cursor));
        CHECK(!acceleration->cursor_show(acceleration->ctx,true));CHECK(m.cr[0x45]&1);
        CHECK(!acceleration->cursor_show(acceleration->ctx,false));
        {   /* fx-gamecursor2: the streams cursor's colour stack (CR4A/CR4B)
             * gets the exact RGB fbdev passes, low byte first, not the packed
             * pixel re-expanded (0x123456 at 16 bpp would be 0x103452). */
            struct savage2d *sc=acceleration->ctx;
            CHECK(savage_ddx_cursor_truecolor(sc->ddx));
            struct accel_cursor exact={.mask={0x80000000},.image={0x80000000},.foreground=0x1234,.background=0x0a0b,
                .foreground_rgb=0x123456,.background_rgb=0x0a0b0c,.exact_rgb=true};
            CHECK(!acceleration->cursor_set(acceleration->ctx,&exact));
            CHECK(m.colour[0][0]==0x56 && m.colour[0][1]==0x34 && m.colour[0][2]==0x12);
            CHECK(m.colour[1][0]==0x0c && m.colour[1][1]==0x0b && m.colour[1][2]==0x0a);
            /* without exact colours: the packed pixel expanded, as before */
            struct accel_cursor packed={.mask={0x80000000},.image={0x80000000},.foreground=bpp==16 ? 0xf800u : 0xff0000u};
            CHECK(!acceleration->cursor_set(acceleration->ctx,&packed));
            CHECK(m.colour[0][0]==0 && m.colour[0][1]==0 && m.colour[0][2]==0xff);
            printf("fx-gamecursor2 Savage cursor colours at %u bpp: exact RGB to CR4A/CR4B PASS\n",bpp);
        }
        /* fx-deskaccel round 3: accel_ops.flip is the DDX's AdjustFrame
         * (MM81C0/MM81C4); rows outside the engine-only rows or not a
         * multiple of 32 are refused; a stop shows row 0 again. */
        CHECK(acceleration->flip!=NULL);
        struct savage2d *se=acceleration->ctx;
        uint32_t page=(device.height+31u)&~31u, pitch=savage_ddx_pitch(se->ddx);
        uint32_t rows=se->rows,first=se->offscreen_first; bool ok=se->offscreen_ok;
        se->rows=device.height; se->offscreen_ok=false;
        CHECK(acceleration->flip(acceleration->ctx,page,false)==-EINVAL);   /* no engine-only rows */
        se->rows=page+device.height+64; se->offscreen_first=device.height; se->offscreen_ok=true;
        CHECK(acceleration->flip(acceleration->ctx,page+8,false)==-EINVAL);  /* upstream would round it */
        CHECK(acceleration->flip(acceleration->ctx,page+96,false)==-EINVAL); /* past the rows */
        CHECK(!acceleration->flip(acceleration->ctx,page,false) && se->scanout_row==page);
        CHECK((m.reg[0x81c4/4]&0x7ffffff8u)==page*pitch || (m.reg[0x81c0/4]&0x7ffffff8u)==page*pitch);
        se->rows=rows; se->offscreen_first=first; se->offscreen_ok=ok;
        /* fx-deskaccel round 6: accel_ops.crtc_lines decodes the vertical
         * timing as vgaHWInit (CR06/CR07/CR10/CR12) and SavageModeInit (CR5E
         * bit 10s) program it: VESA DMT 1024x768 at 60 Hz, then a CRTC whose
         * counts need bit 10. */
        CHECK(acceleration->crtc_lines!=NULL);
        {
            uint8_t saved[256]; memcpy(saved,m.cr,sizeof(saved));
            static const uint32_t timing[2][3]={{806,771,768},{1250,1201,1200}};
            for (unsigned i=0;i<2;i++) {
                uint32_t vt=timing[i][0]-2u, vrs=timing[i][1], vde=timing[i][2]-1u, total=0, sync=0, shown=0;
                m.cr[0x06]=(uint8_t)vt; m.cr[0x10]=(uint8_t)vrs; m.cr[0x12]=(uint8_t)vde;
                m.cr[0x07]=(uint8_t)((vt&0x100u)>>8|(vde&0x100u)>>7|(vrs&0x100u)>>6|(vrs&0x100u)>>5|0x10u|
                                     (vt&0x200u)>>4|(vde&0x200u)>>3|(vrs&0x200u)>>2);
                m.cr[0x5e]=(uint8_t)((vt&0x400u)>>10|(vde&0x400u)>>9|(vrs&0x400u)>>8|(vrs&0x400u)>>6|0x40u);
                CHECK(!acceleration->crtc_lines(acceleration->ctx,&total,&sync,&shown));
                CHECK(total==timing[i][0] && sync==timing[i][1] && shown==timing[i][2]);
            }
            memcpy(m.cr,saved,sizeof(saved));
            printf("fx-deskaccel Savage CRTC lines: total/sync start/display from CR06/CR07/CR10/CR12/CR5E PASS\n");
        }
        CHECK(!acceleration->stop(acceleration->ctx) && !se->scanout_row);
        CHECK(!(m.reg[0x81c4/4]&0x7ffffff8u) || !(m.reg[0x81c0/4]&0x7ffffff8u));
        finish();
    }
    for(unsigned bpp=16;bpp<=32;bpp+=16){
        prepare(bpp);
        struct savage2d *se=acceleration->ctx;
        uint32_t page=(device.height+31u)&~31u, pitch=savage_ddx_pitch(se->ddx);
        se->rows=page+device.height+64; se->offscreen_first=device.height; se->offscreen_ok=true;
        CHECK(!acceleration->flip(acceleration->ctx,page,false) && se->scanout_row==page);
        /* fx-hlplay round 5: every way out of the engine shows row 0. The
         * register that carried the page is the one checked (on SuperSavage
         * ADDR0 holds only bit 31, so "either register is 0" proves nothing). */
        unsigned start_reg=(m.reg[0x81c4/4]&0x7ffffff8u)==page*pitch ? 0x81c4u/4u : 0x81c0u/4u;
        CHECK((m.reg[start_reg]&0x7ffffff8u)==page*pitch);
        /* (a) A quarantine caused by a failed DDX request: d->error is held
         * (status reads all-ones), so every DDX register write is dropped;
         * the display start must still return to row 0. */
        m.dead=true;
        struct fb_rect dead_fill={0,0,4,4};
        CHECK(acceleration->fill_rect(acceleration->ctx,&dead_fill,0)<0 && se->quarantined);
        CHECK(!se->scanout_row && !(m.reg[start_reg]&0x7ffffff8u));
        m.dead=false;
        printf("fx-hlplay savage quarantine with a retained DDX error homes the scanout bpp=%u PASS\n",bpp);
        /* (b) panic_home: register stores only, whatever the engine state. */
        CHECK(acceleration->panic_home!=NULL);
        se->quarantined=false; se->active=true; se->cpu_safe=true;
        se->scanout_row=page; m.reg[start_reg]=page*pitch|(m.reg[start_reg]&~0x7ffffff8u);
        acceleration->panic_home(acceleration->ctx);
        CHECK(!se->scanout_row && !(m.reg[start_reg]&0x7ffffff8u));
        /* (c) a 3D quarantine taken without the presenter owes the home to
         * the next presenter-held call (owed_fault). */
        se->quarantined=false; se->active=true; se->cpu_safe=true; se->render3d_fault=false;
        se->scanout_row=page; m.reg[start_reg]=page*pitch|(m.reg[start_reg]&~0x7ffffff8u);
        savage2d_render3d_fault(se,false);
        CHECK(se->quarantined && se->fault_owed);
        CHECK(!acceleration->cursor_off(acceleration->ctx));
        CHECK(!se->fault_owed && !se->scanout_row && !(m.reg[start_reg]&0x7ffffff8u));
        /* (d) a stop whose idle proof fails (-EIO) still shows row 0. */
        se->quarantined=false; se->active=true; se->render3d_fault=false; se->final_idle_checked=false;
        se->scanout_row=page; m.reg[start_reg]=page*pitch|(m.reg[start_reg]&~0x7ffffff8u);
        se->cpu_safe=false; se->status_ready=true; m.dead=true;
        CHECK(acceleration->stop(acceleration->ctx)==-EIO);
        CHECK(!se->scanout_row && !(m.reg[start_reg]&0x7ffffff8u));
        m.dead=false; se->cpu_safe=true; se->quarantined=false; se->active=true;
        printf("fx-hlplay savage panic_home, owed 3D quarantine and failed stop home the scanout bpp=%u PASS\n",bpp);
        finish();
    }
    boot_fixture_accel(false);g_boot.display.tag=CBI_DISPLAY_TAG;
    fbdev_accel_schedule(&settings_vfs);run_accel_init();
    CHECK(acceleration==&engine.ops && engine.active && engine.cpu_safe && !engine.quarantined);
    /* fx-savagecob: SuperSavage takes the upstream default COB (DisableCOB
     * off): 128 KiB at the end of the 8 MiB, the cursor page below it, and
     * the PIO credit includes it. The old glue requested DisableCOB. */
    CHECK(cob_claim>=0 && cursor_claim>=0 && offscreen_claim>=0);
    CHECK(engine.cob_offset==0x7e0000 && engine.cob_entries==SAVAGE_COB_BYTES/4u && engine.cursor_offset==0x7df000);
    CHECK(binding_resources[5].start==device.phys+0x7e0000 && binding_resources[5].state==RS_ACTIVE);
    CHECK(m.reg[0x48c14/4]==((0x7e0000u>>11)|(2u<<29)) && (m.reg[BCI_CONTROL/4]&0xcu)==0xcu);
    CHECK(log_matches("savage cob offset=007e0000 entries=32768 index=2 installed=2097152 firmware=8388608")==1);
    {
        /* fx-deskaccel round 3: CIUKI_ACCEL_FLIP through fbdev: row 0, or a
         * 32-row aligned page wholly in the engine-only rows of the current
         * epoch; the grant's close shows row 0 again (fbdev_scanout_home). */
        struct ciuki_accel_request q=request(CIUKI_ACCEL_FLIP);
        q.rect=(struct ciuki_rect){0,0,0,0,device.width,device.height};
        CHECK(fbdev_accel_request(&q)>=0 && !engine.scanout_row);
        uint32_t saved_rows=engine.rows,saved_first=engine.offscreen_first; bool saved_ok=engine.offscreen_ok;
        int saved_write=engine.write_state;
        if (!acceleration->offscreen(acceleration->ctx,NULL)) {
            /* This fixture leases no engine-only rows: give the owner some. */
            engine.offscreen_first=device.height; engine.rows=((device.height+31u)&~31u)+device.height+32u;
            engine.offscreen_ok=true; if (engine.write_state<=0) engine.write_state=1;
        }
        uint32_t first=0,end=acceleration->offscreen(acceleration->ctx,&first),page=(first+31u)&~31u;
        q.rect.dst_y=(int32_t)device.height+1; q.background=video_cache_epoch; CHECK(fbdev_accel_request(&q)==-EINVAL);
        q.rect.dst_y=0; q.rect.height=device.height-1; CHECK(fbdev_accel_request(&q)==-EINVAL);
        q.rect.height=device.height;
        if (end>=page+device.height) {
            q.rect.dst_y=(int32_t)page; q.background=video_cache_epoch+1; CHECK(fbdev_accel_request(&q)==-EAGAIN);
            q.background=video_cache_epoch; CHECK(fbdev_accel_request(&q)>=0 && engine.scanout_row==page && scanout_row==page);
            fbdev_scanout_home(); CHECK(!engine.scanout_row && !scanout_row);
            CHECK(fbdev_accel_request(&q)>=0 && engine.scanout_row==page);
            CHECK(!fbdev_render3d_enter(device.generation)); CHECK(!engine.scanout_row && !scanout_row);
            fbdev_render3d_leave();
            printf("fx-deskaccel fbdev flip: page %u of rows %u-%u shown and homed PASS\n",page,first,end);
        } else CHECK(!"no engine-only page");
        engine.rows=saved_rows; engine.offscreen_first=saved_first; engine.offscreen_ok=saved_ok; engine.write_state=saved_write;
    }
    {
        /* fx-deskmotion2: CIUKI_ACCEL_COPY_MARK through fbdev and the owner's
         * copy_mark: the upstream EXA copy without SavageEXASync, the engine
         * not CPU-safe until WAIT_MARKER's sync_engine (the owner's bounded
         * idle poll); QUERY advertises the markers. */
        struct ciuki_accel_request q=request(CIUKI_ACCEL_QUERY);
        CHECK(fbdev_accel_request(&q)&(int)CIUKI_ACCEL_CAP_MARKERS);
        uint64_t ops=engine.operations, waits=engine.idle_waits, marked=engine.marked;
        q=request(CIUKI_ACCEL_COPY_MARK); q.rect=(struct ciuki_rect){0,0,8,4,64,32};
        int m1=fbdev_accel_request(&q);
        CHECK(m1>0 && engine.operations==ops+1 && engine.marked==marked+1 && !engine.cpu_safe && engine.idle_waits==waits);
        CHECK(!fbdev_cpu_ready());
        q=request(CIUKI_ACCEL_WAIT_MARKER); q.colour=(uint32_t)m1;
        CHECK(fbdev_accel_request(&q)>=0 && engine.cpu_safe && engine.idle_waits==waits+1 && !engine.quarantined);
        CHECK(fbdev_accel_request(&q)==0 && engine.idle_waits==waits+1);   /* passed: no second wait */
        /* An entry that needs the engine idle (here the offscreen cache
         * give-back, a no-op while the lease is held) waits for a queued
         * marked copy first, once. */
        q=request(CIUKI_ACCEL_COPY_MARK); q.rect=(struct ciuki_rect){0,0,8,4,64,32};
        CHECK(fbdev_accel_request(&q)>0 && !engine.cpu_safe && engine.mark_pending);
        CHECK(!savage2d_cache_transfer(&engine,false));
        CHECK(engine.cpu_safe && !engine.mark_pending && engine.idle_waits==waits+2 && !engine.quarantined);
        printf("fx-deskmotion2 Savage marked copy: queued without SavageEXASync, proven by one owner idle wait, settled before an entry that needs the engine idle PASS\n");
    }
    {
        /* fx-animfluid round 4: the off-screen rows' kernel WC alias. Not
         * mapped while the MTRR does not cover them; mapped from the first
         * off-screen row once it does; offscreen_cpu only while the rows are
         * the engine's and proven; a WRITE into them is a CPU copy (no BCI
         * host data); revoked when the 3D owner takes the rows and at stop. */
        CHECK(offscreen_claim>=0 && !offscreen_alias && binding_wc_extends>=1 && !binding_wc_aliases);
        CHECK(binding_wc_extent==offscreen_end_row*engine.fb->pitch);
        binding_wc=true; offscreen_map(engine.fb);
        CHECK(offscreen_alias==binding_wc_rows && binding_wc_aliases==1);
        CHECK(binding_wc_phys==device.phys+offscreen_first_row*engine.fb->pitch);
        CHECK(binding_wc_bytes==(offscreen_end_row-offscreen_first_row)*engine.fb->pitch);
        CHECK(log_matches("savage offscreen-cpu first=")>=1);
        bool saved_ok=engine.offscreen_ok; int saved_write=engine.write_state;
        engine.offscreen_ok=true; if (engine.write_state<=0) engine.write_state=1;
        uint32_t f=0,e=0,pitch=0;
        CHECK(offscreen_cpu(&engine,&f,&e,&pitch)==binding_wc_rows && f==offscreen_first_row && e==offscreen_end_row &&
              pitch==engine.fb->pitch);
        struct ciuki_accel_request q=request(CIUKI_ACCEL_QUERY);
        CHECK(fbdev_accel_request(&q)&(int)CIUKI_ACCEL_CAP_OFFSCREEN_WC);
        uint32_t px[8*2]; for (unsigned i=0;i<16;i++) px[i]=0x00a0b0c0u+i;
        struct fb_rect dst={4,(int32_t)offscreen_first_row+3,8,2};
        uint64_t writes=engine.writes, ops=engine.operations;
        CHECK(!fbdev_accel_write_epoch(device.generation,&dst,&dst,px,32,video_cache_epoch));
        CHECK(engine.writes==writes && engine.operations==ops);   /* no upstream upload */
        unsigned bpp=engine.fb->bpp/8u;
        CHECK(binding_wc_rows[3u*pitch+4u*bpp]!=0 || binding_wc_rows[3u*pitch+4u*bpp+1]!=0);
        engine.offscreen_ok=false;   /* not proven (a fresh lease): no alias handed out */
        CHECK(!offscreen_cpu(&engine,&f,&e,&pitch));
        engine.offscreen_ok=true;
        CHECK(!savage2d_cache_transfer(&engine,true) && !offscreen_alias && !offscreen_cpu(&engine,&f,&e,&pitch));
        CHECK(!savage2d_cache_transfer(&engine,false) && offscreen_alias==binding_wc_rows && binding_wc_aliases==2);
        engine.offscreen_ok=saved_ok; engine.write_state=saved_write;
        puts("fx-animfluid Savage off-screen WC alias: mapped under the extended MTRR range, gated, CPU WRITE without BCI upload, revoked for the 3D owner PASS");
    }
    {
        /* fx-anim3d round 5 (lead decision 2026-11-22 21:25 item 1): a take
         * that keeps the first rows of the off-screen area for the 2D cache
         * (the desktop's animation client): the 2D claim shrinks to them,
         * their proof and contents stay, OFFSCREEN and the WC alias end at
         * them, an engine copy beyond them is refused; the return grows the
         * claim back without proving the kept rows again. */
        bool saved_ok=engine.offscreen_ok; int saved_write=engine.write_state;
        engine.offscreen_ok=true; if (engine.write_state<=0) engine.write_state=1;
        const int write_state=engine.write_state;
        const uint32_t pitch=engine.fb->pitch, total=offscreen_end_row-offscreen_first_row, keep=total/4u;
        CHECK(offscreen_claim==4 && offscreen_alias && total>8);
        /* Nothing would be left to the 3D owner: refused, nothing changed. */
        engine.cache_keep_rows=total;
        CHECK(savage2d_cache_transfer(&engine,true)==-EINVAL && !engine.cache_keep_rows && offscreen_claim==4 &&
              engine.rows==offscreen_end_row && offscreen_alias);
        engine.cache_keep_rows=keep;
        CHECK(!savage2d_cache_transfer(&engine,true) && !engine.cache_keep_rows);
        CHECK(offscreen_claim==4 && binding_resources[4].state==RS_ACTIVE &&
              binding_resources[4].start==device.phys+offscreen_first_row*pitch &&
              binding_resources[4].end==device.phys+(offscreen_first_row+keep)*pitch);
        CHECK(engine.rows==offscreen_first_row+keep && engine.offscreen_ok && engine.write_state==write_state);
        uint32_t f=0,e=0,p=0;
        CHECK(offscreen_rows(&engine,&f)==offscreen_first_row+keep && f==offscreen_first_row);
        CHECK(offscreen_cpu(&engine,&f,&e,&p)==binding_wc_rows && e==offscreen_first_row+keep &&
              binding_wc_bytes==keep*pitch && binding_wc_phys==device.phys+offscreen_first_row*pitch);
        struct ciuki_accel_request q=request(CIUKI_ACCEL_OFFSCREEN);
        int rows=fbdev_accel_request(&q);
        CHECK(rows>0 && ((uint32_t)rows&0xffffu)==offscreen_first_row && ((uint32_t)rows>>16)==offscreen_first_row+keep);
        q=request(CIUKI_ACCEL_COPY); q.background=video_cache_epoch;
        q.rect=(struct ciuki_rect){0,(int32_t)(offscreen_first_row+keep),0,0,16,4};   /* from the 3D owner's rows */
        CHECK(fbdev_accel_request(&q)==-EINVAL);
        q.rect=(struct ciuki_rect){0,0,0,(int32_t)(offscreen_first_row+keep-4u),16,8};   /* across the kept end */
        CHECK(fbdev_accel_request(&q)==-EINVAL);
        /* Only a whole claim is split. */
        engine.cache_keep_rows=keep;
        CHECK(savage2d_cache_transfer(&engine,true)==-EINVAL && !engine.cache_keep_rows && engine.rows==offscreen_first_row+keep);
        CHECK(!savage2d_cache_transfer(&engine,false));
        CHECK(offscreen_claim==4 && binding_resources[4].state==RS_ACTIVE &&
              binding_resources[4].end==device.phys+offscreen_end_row*pitch && engine.rows==offscreen_end_row &&
              engine.offscreen_ok && engine.write_state==write_state && offscreen_alias==binding_wc_rows &&
              binding_wc_bytes==total*pitch);
        CHECK(offscreen_cpu(&engine,&f,&e,&p)==binding_wc_rows && e==offscreen_end_row);
        /* A whole take and its return are as before (proved again). */
        CHECK(!savage2d_cache_transfer(&engine,true) && engine.rows==engine.height && !offscreen_alias && offscreen_claim<0);
        CHECK(!savage2d_cache_transfer(&engine,false) && engine.rows==offscreen_end_row && !engine.offscreen_ok && offscreen_alias);
        engine.offscreen_ok=saved_ok; engine.write_state=saved_write;
        puts("fx-anim3d round 5 Savage partial take: kept rows claimed alone with their proof, OFFSCREEN/WC alias/engine bounds at the kept end, return grows the claim back PASS");
    }
    CHECK(!acceleration->stop(acceleration->ctx));
    for(unsigned i=1;i<=5;i++)CHECK(binding_resources[i].state==RS_RELEASED);
    CHECK(!engine.active && !engine.ddx && !offscreen_alias);finish();
    binding_wc=false;
    puts("Savage production accel_ops: upstream fill/copy and cursor conversion, 16/32-bit pixels, VT stop PASS");
    boot_fixture_accel(false);g_boot.display.tag=CBI_DISPLAY_TAG;
    fbdev_accel_schedule(&settings_vfs);run_accel_init();
    CHECK(acceleration==&engine.ops && engine.active && !engine.quarantined);
    {
        if (!acceleration->offscreen(acceleration->ctx,NULL)) {
            engine.offscreen_first=device.height; engine.rows=((device.height+31u)&~31u)+device.height+32u;
            engine.offscreen_ok=true; if (engine.write_state<=0) engine.write_state=1;
        }
        uint32_t first=0,end=acceleration->offscreen(acceleration->ctx,&first),page=(first+31u)&~31u;
        CHECK(end>=page+device.height);
        /* fx-hlplay round 5, on the merged tree: a lease flipped by fbdev
         * (method engine through the owner's accel_ops.flip) returns to
         * row 0 when the owner stops or quarantines, and fbdev then
         * releases its flip state. */
        uint32_t pitch=savage_ddx_pitch(engine.ddx);
        unsigned start_reg=0x81c4u/4u;
        const char *how=0; uint32_t hidden=0;
        uint32_t lease_page=fbdev_flip_page(device.generation,&how,&hidden);
        CHECK(lease_page==page && how && !strcmp(how,"engine") && hidden==page);
        CHECK(!fbdev_flip_show(device.generation,lease_page) && engine.scanout_row==lease_page);
        if ((m.reg[start_reg]&0x7ffffff8u)!=lease_page*pitch) start_reg=0x81c0u/4u;
        CHECK((m.reg[start_reg]&0x7ffffff8u)==lease_page*pitch);
        /* fx-gq3b: a sliced engine request between two slices (accel_pause:
         * presenter free, accel_inflight and the owner's pause hook its own)
         * is never borrowed by the flip paths. Before: fbdev_flip_show,
         * fbdev_flip_settle, the retrace timing and fbdev_flip_home ran the
         * engine under that claim and service_end cleared accel_inflight and
         * the pause hook while the request was still in flight. */
        {
            uint64_t before_settle;
            accel_inflight=true; engine.pause=held_pause; engine.pause_arg=&engine;
            uint64_t t0=g_ticks;
            CHECK(fbdev_flip_show(device.generation,0)==-EBUSY);
            CHECK(g_ticks-t0==FLIP_CLAIM_WAIT_MS);                       /* bounded, presenter released per tick */
            CHECK(accel_inflight && engine.pause==held_pause && engine.pause_arg==&engine);
            CHECK(engine.scanout_row==lease_page && (m.reg[start_reg]&0x7ffffff8u)==lease_page*pitch);
            CHECK(flip_retrace_period_us(acceleration)==0 && accel_inflight && engine.pause==held_pause);
            lease_flip.shown_ms=g_ticks; before_settle=g_ticks;
            CHECK(!fbdev_flip_settle(device.generation));               /* the timed wait, no engine wait */
            CHECK(accel_inflight && engine.pause==held_pause && g_ticks>before_settle);
            /* The claim ends within the bound: the flip runs, as before. */
            accel_inflight=false; engine.pause=NULL; engine.pause_arg=NULL;
            CHECK(!fbdev_flip_show(device.generation,0) && engine.scanout_row==0);
            CHECK(!fbdev_flip_show(device.generation,lease_page) && engine.scanout_row==lease_page);
            /* Lease end under a claim that outlives the bound: the display
             * start alone (panic_home), claim and pause hook kept. */
            accel_inflight=true; engine.pause=held_pause; engine.pause_arg=&engine;
            t0=g_ticks;
            fbdev_flip_home();
            CHECK(g_ticks-t0==FLIP_CLAIM_WAIT_MS && !lease_flip.row);
            CHECK(!(m.reg[start_reg]&0x7ffffff8u) && !engine.scanout_row);
            CHECK(accel_inflight && engine.pause==held_pause && engine.pause_arg==&engine);
            CHECK(!claim_borrows);
            accel_inflight=false; engine.pause=NULL; engine.pause_arg=NULL;
            /* A lease that flipped, then opened a 3D client (pinned claim:
             * flip_engine_ready refuses): its end homes the display start
             * with the register program at once, the claim untouched.
             * Before: nothing homed the page while 3D presented to row 0. */
            CHECK(fbdev_flip_page(device.generation,&how,&hidden)==lease_page);
            CHECK(!fbdev_flip_show(device.generation,lease_page) && (m.reg[start_reg]&0x7ffffff8u)==lease_page*pitch);
            const struct accel_ops *pinned3d=acceleration;
            render3d_pin_acceleration=pinned3d; accel_inflight=true;
            CHECK(fbdev_flip_show(device.generation,0)==-EIO);          /* refused at once, no wait */
            t0=g_ticks;
            fbdev_flip_home();
            CHECK(g_ticks==t0 && !lease_flip.row && !(m.reg[start_reg]&0x7ffffff8u) && !engine.scanout_row);
            CHECK(accel_inflight && render3d_pin_acceleration==pinned3d);
            render3d_pin_acceleration=0; accel_inflight=false;
            /* The lease's flip again, for the checks below. */
            CHECK(fbdev_flip_page(device.generation,&how,&hidden)==lease_page);
            CHECK(!fbdev_flip_show(device.generation,lease_page) && engine.scanout_row==lease_page);
            CHECK((m.reg[start_reg]&0x7ffffff8u)==lease_page*pitch);
            printf("fx-gq3b flip paths under another request's engine claim: bounded wait then -EBUSY, timed settle, register home (also under a pinned 3D claim), claim and pause hook kept PASS\n");
        }
        /* Panic: lock-free home of every family that flips (fbdev). */
        fbdev_panic_scanout_home();
        CHECK(!engine.scanout_row && !(m.reg[start_reg]&0x7ffffff8u));
        CHECK(!fbdev_flip_show(device.generation,lease_page) && engine.scanout_row==lease_page);
        /* Quarantine with a retained DDX error (status all-ones). */
        m.dead=true;
        struct fb_rect dead_fill={0,0,4,4};
        CHECK(acceleration->fill_rect(acceleration->ctx,&dead_fill,0)<0 && engine.quarantined);
        m.dead=false;
        CHECK(!engine.scanout_row && !(m.reg[start_reg]&0x7ffffff8u));
        CHECK(!fbdev_flip_page(device.generation,&how,&hidden) && !lease_flip.row);
        fbdev_flip_home();
        CHECK(!(m.reg[start_reg]&0x7ffffff8u));
        printf("fx-hlplay lease flip page %u: panic and Savage quarantine show row 0, fbdev releases the page PASS\n",lease_page);
    }
    finish();

    /* fx-q3lease item 3: an attempt that meets a mode transaction in flight
     * (a firmware full-screen lease or its revoke) defers; it neither
     * quarantines the engine nor turns the session summary to software. */
    boot_fixture_accel(false);summary(true,NULL);
    struct fb_device absent=*fbdev_get();absent.present=false;
    CHECK(!savage2d_eligible(&absent));
    CHECK(!engine.quarantined && !attempt_blocked && summary_state.accelerated);
    CHECK(log_matches("savage deferred reason=framebuffer_absent quarantined=0")==1);
    CHECK(!log_matches("savage quarantined reason=framebuffer_absent") && !log_matches("reason=framebuffer_absent used"));
    finish();
    puts("Savage owner: a framebuffer absent during a mode transaction defers without quarantine or summary change PASS");

    /* fx-kmod K2: SAVAGE.CKM. The fixture's provider stands for register.c's (the same savage2d
     * hooks; module.c's records against register.c are the build's check_descriptor and the real
     * loader over the built module). The stub is nominated from the manifest alone (no Savage code
     * runs), fbdev's marker worker loads it (the fake kmod_bind) and activates it, the production
     * unload query (fbdev display_ops_query) refuses while a 3D claim is parked (busy_3d) or a mode
     * change is in flight (busy_change), the stop releases every claim and withdraws the lockup
     * reporter, the 2D exit gives the windows back once, and a reload loads and activates again. */
    boot_fixture_accel(false); display_driver_unbind();
    unsigned binds_before=legacy_binds, commits_before=legacy_commits;
    const struct display_driver *stub=display_driver_bind(&device);
    CHECK(stub && display_driver_is_stub(stub) && !stub->probe && !stub->start && !stub->eligible);
    CHECK(!strcmp(stub->id,"s3savage") && !binding_claims && !m.packets);
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(acceleration==&engine.ops && legacy_binds==binds_before+1 && legacy_commits==commits_before+1);
    CHECK(display_driver_bound()==&s3savage_driver && reg_claim>=0 && registers);
    struct kmod_binding bound_module={LEGACY_BINDING_INDEX,LEGACY_BINDING_GENERATION};
    const char *why=NULL;
    CHECK(!display_ops_query(bound_module,&why) && !why);
    render3d_pin_acceleration=acceleration;
    CHECK(display_ops_query(bound_module,&why)==1 && !strcmp(why,"busy_3d"));
    render3d_pin_acceleration=NULL; changing=true;
    CHECK(display_ops_query(bound_module,&why)==1 && !strcmp(why,"busy_change"));
    changing=false; window_releases=0;
    savage2d_module_release(); CHECK(!window_releases && register_window);         /* live: the windows stay */
    unsigned stop_costs=log_matches("[accel] savage stop-cost us=");
    CHECK(!acceleration->stop(acceleration->ctx)); acceleration=NULL;
    CHECK(log_matches("[accel] savage stop-cost us=")==stop_costs+1 && log_matches("leave_vt=own")>=1);   /* fx-modeset */
    /* fx-gtad3d round 3: the stop's hardware delays and safe-point time. */
    {
        const char *cost=0;
        for (unsigned i=0;i<accel_count && i<ACCEL_LOG_CAP;i++)
            if (strstr(accel_log[i],"[accel] savage stop-cost us=")) cost=accel_log[i];
        CHECK(cost && strstr(cost," delays=") && strstr(cost," delay_us=") && strstr(cost," wait_us=") && strstr(cost," level="));
    }
    CHECK(reg_claim<0 && cursor_claim<0 && port_claim<0 && offscreen_claim<0 && cob_claim<0 && !registers && !cursor_mapping);
    savage2d_module_release();
    CHECK(window_releases>=1 && !register_window && !cursor_window && !mmio_window && !scratch_window && !offscreen_window);
    unsigned released_once=window_releases;
    savage2d_module_release(); CHECK(window_releases==released_once);           /* nothing left to give back */
    if (savage_engine_ddx_module_release) savage_engine_ddx_module_release();      /* the engine DDX's VGA snapshot run */
    display_driver_unbind(); CHECK(!display_driver_bound());
    finish(); boot_fixture_accel(false); fbdev_accel_schedule(&settings_vfs); run_accel_init();     /* reload */
    CHECK(acceleration==&engine.ops && legacy_binds==binds_before+2 && reg_claim>=0);
    CHECK(!acceleration->stop(acceleration->ctx)); acceleration=NULL; savage2d_module_release();
    CHECK(window_releases>released_once && !register_window);
    finish();
    puts("Savage owner: SAVAGE.CKM stub nomination, worker load, busy_3d/busy_change query, stop, exit, reload PASS");
    return failures?1:0;
}
