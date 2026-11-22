/* fx-ota ssh (review A): the SSH lineage's panel snapshot,
 * display_capture_system (core/display_present.c), through the production
 * fbdev readback (fbdev_capture_rows) and the existing display fixture.
 *
 * Every band buffer is its own heap block of exactly the pages the kernel
 * asked for, and the user buffer is exactly width*height*4 bytes, so
 * AddressSanitizer reports any write or copy past either. On 853cc0aec the
 * band was sized with the mode's bytes per pixel while the in-place
 * conversion writes 4 bytes a pixel: at 1024x768x16 a 64 KiB band received
 * 128 KiB. Covered: 16 bpp (RGB565, pitch padding, widths that do and do
 * not divide 64 KiB, the 2048-pixel limit), 32 bpp, and the fixed RGB332
 * 8-bit palette (no lease: the desktop's system palette; an INDEX8 lease's
 * DAC palette is display_present_frames_test.c indexed_capture). SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_PRESENT_MODE_TEST
#define main display_existing_main
#include "display_test.c"
#undef main
#include <ciuki/win32.h>
#include <ciuki/present_abi.h>
#include <ciuki/selftest.h>

/* ---- contiguous kernel pages: one exact heap block per allocation ---- */
struct block { uint32_t token; unsigned pages, freed; uint8_t *data; };
static struct block blocks[4];
static uint32_t next_token = 0x100000;
static unsigned contig_calls, contig_pages_max;
uint32_t pmm_alloc_contig(uint32_t pages)
{
    for (unsigned i = 0; i < 4; i++)
        if (!blocks[i].data) {
            blocks[i] = (struct block){ next_token, pages, 0, malloc((size_t)pages * 4096) };
            assert(blocks[i].data);
            next_token += (pages + 1) * 4096;
            contig_calls++;
            if (pages > contig_pages_max) contig_pages_max = pages;
            return blocks[i].token;
        }
    return 0;
}
uint32_t pmm_alloc(void) { return 0; }
void pmm_free(uint32_t page)
{
    for (unsigned i = 0; i < 4; i++) {
        struct block *b = &blocks[i];
        if (b->data && page >= b->token && page < b->token + b->pages * 4096) {
            assert(!((page - b->token) & 4095));
            if (++b->freed == b->pages) { free(b->data); *b = (struct block){ 0 }; }
            return;
        }
    }
    assert(!"pmm_free of an unknown page");
}
static void *host_p2v(uint32_t token)
{
    for (unsigned i = 0; i < 4; i++)
        if (blocks[i].data && token >= blocks[i].token && token < blocks[i].token + blocks[i].pages * 4096)
            return blocks[i].data + (token - blocks[i].token);
    assert(!"P2V of an unknown page");
    return 0;
}
static bool blocks_free(void) { for (unsigned i = 0; i < 4; i++) if (blocks[i].data) return false; return true; }

/* ---- user memory: the record in the fixture's window, pixels at USER_BASE ---- */
#define USER_BASE 0x400000u
static uint8_t *user_pixels;
static uint32_t user_bytes;
static unsigned pins_live, user_writes;
int ua_pin(struct uaddr *u, struct ua_pin *pin, uint32_t base, uint32_t n, bool write)
{
    (void)u; (void)pin; (void)write;
    if (base < USER_BASE || base - USER_BASE > user_bytes || n > user_bytes - (base - USER_BASE)) return -EFAULT;
    pins_live++; return 0;
}
void ua_unpin(struct uaddr *u, struct ua_pin *pin) { (void)u; (void)pin; assert(pins_live); pins_live--; }
int ua_read(const struct uaddr *u, void *out, uint32_t base, uint32_t n) { (void)u; (void)out; (void)base; (void)n; return -EFAULT; }
int ua_write(const struct uaddr *u, uint32_t dst, const void *src, uint32_t n)
{
    (void)u;
    if (dst < USER_BASE || dst - USER_BASE > user_bytes || n > user_bytes - (dst - USER_BASE)) return -EFAULT;
    memcpy(user_pixels + (dst - USER_BASE), src, n); /* reads n bytes of the band: ASan checks it */
    user_writes++; return 0;
}
void kpreempt_point(void) {}
bool w32_service_desktop_client(struct process *p, uint32_t pid) { (void)p; (void)pid; return false; }
bool channel_connected(const struct process *a, const struct process *b) { (void)a; (void)b; return false; }
gen_t gen_alloc(void) { return ++generation; }
static struct proc_thread caller_thread = { .process = &other };
struct proc_thread *proc_thread_for(const struct task *task) { (void)task; return &caller_thread; }

#undef P2V
#define P2V(p) host_p2v(p)
#include "../../src/kernel/core/display_present.c"

#define RECORD 64u
static int snapshot(struct ciuki_display_capture *q)
{
    memcpy(user + RECORD, q, sizeof(*q));
    int e = display_capture_system(&other, RECORD);
    memcpy(q, user + RECORD, sizeof(*q));
    return e;
}
static uint32_t pattern(unsigned x, unsigned y) { return x * 2654435761u ^ y * 40503u ^ (x << 7) ^ y; }
static unsigned widen(uint32_t v, unsigned bits)
{
    if (bits==2 || bits==3) return v*255u/((1u<<bits)-1);
    if (bits == 5) return (v << 3) | (v >> 2);
    if (bits == 6) return (v << 2) | (v >> 4);
    return v;
}
static bool x555;
/* Program a direct-colour scanout on the mapped boot framebuffer and fill it. */
static void scanout(unsigned width, unsigned height, unsigned bpp, unsigned pitch)
{
    fixture();
    assert((uint64_t)pitch * height <= device.size && pitch >= width * (bpp / 8));
    device.width = width; device.height = height; device.bpp = bpp; device.pitch = pitch;
    if (bpp == 16) { device.red_size = 5; device.red_pos = 11; device.green_size = 6; device.green_pos = 5; device.blue_size = 5; device.blue_pos = 0; }
    /* fx-hlplay round 4: x1r5g5b5 with bit 15 reserved (VBE mode 110h). */
    if (bpp == 16 && x555) { device.red_pos = 10; device.green_size = 5; device.rsvd_size = 1; device.rsvd_pos = 15; }
    if (bpp == 8) { device.red_size = 3; device.red_pos = 5; device.green_size = 3; device.green_pos = 2; device.blue_size = 2; device.blue_pos = 0; }
    memset(device.mapped, 0xa5, device.size);
    for (unsigned y = 0; y < height; y++)
        for (unsigned x = 0; x < width; x++) {
            uint32_t v = pattern(x, y);
            uint8_t *at = device.mapped + (size_t)y * pitch + x * (bpp / 8);
            for (unsigned b = 0; b < bpp / 8; b++) at[b] = (uint8_t)(v >> (8 * b));
        }
}
static void check_capture(unsigned width, unsigned height, unsigned bpp, unsigned pitch)
{
    scanout(width, height, bpp, pitch);
    struct ciuki_display_capture q = { .version = CIUKI_DISPLAY_CAPTURE_VERSION, .size = sizeof(q) };
    assert(!snapshot(&q));
    assert(q.width == width && q.height == height && q.pitch == width * 4 && q.bytes == width * height * 4 &&
           q.format == CIUKI_DISPLAY_CAPTURE_XRGB8888);
    user_bytes = q.bytes; user_pixels = malloc(user_bytes); assert(user_pixels);
    q.address = USER_BASE; q.capacity = user_bytes - 1; q.bytes = 0;
    assert(snapshot(&q) == -ENOSPC && !contig_calls);
    q.capacity = user_bytes; q.bytes = 0;
    unsigned writes = user_writes;
    assert(!snapshot(&q));
    /* fx-gamesquit item 5: an 8-bit mode adds the indexed read-back table's page. */
    assert(!pins_live && blocks_free() && contig_calls == 1 && contig_pages_max <= 16u + (bpp == 8));
    unsigned band_rows = 65536u / (width * 4); if (!band_rows) band_rows = 1;
    assert(user_writes - writes == (height + band_rows - 1) / band_rows);
    for (unsigned y = 0; y < height; y++)
        for (unsigned x = 0; x < width; x++) {
            uint32_t v = pattern(x, y), want;
            if (bpp == 16 && x555) {
                /* The reserved bit (set in half of the pattern) never shows. */
                v &= 0xffff;
                want = widen((v >> 10) & 31, 5) << 16 | widen((v >> 5) & 31, 5) << 8 | widen(v & 31, 5);
            } else if (bpp == 16) {
                v &= 0xffff;
                want = widen((v >> 11) & 31, 5) << 16 | widen((v >> 5) & 63, 6) << 8 | widen(v & 31, 5);
            } else if (bpp==8) want=widen((v>>5)&7,3)<<16 | widen((v>>2)&7,3)<<8 | widen(v&3,2);
            else want = v & 0xffffff;
            uint32_t got; memcpy(&got, user_pixels + ((size_t)y * width + x) * 4, 4);
            if (got >> 24) { printf("FAIL %ux%ux%u pixel %u,%u: X byte %02x\n", width, height, bpp, x, y, got >> 24); exit(1); }
            if (got != want) { printf("FAIL %ux%ux%u pixel %u,%u: %08x expected %08x\n", width, height, bpp, x, y, got, want); exit(1); }
        }
    free(user_pixels); user_pixels = 0; user_bytes = 0; contig_calls = contig_pages_max = 0;
}
/* fx-q3stab (trial d44cde08, shot_err=11): a full-screen game holds the
 * presenter for its frames; the capture waits for a gap (bounded) instead of
 * answering -EAGAIN at the first busy band. The presenter is modelled busy
 * through batch_owner (present_begin refuses) until the Nth 1 ms sleep. */
static unsigned busy_capture_sleeps, busy_capture_until;
static void busy_capture_sleep(void) { if (++busy_capture_sleeps == busy_capture_until) batch_owner = 0; }
static void check_busy_capture(unsigned until, int expect)
{
    static struct display_batch *busy_job;
    scanout(640, 480, 32, 4112);
    struct ciuki_display_capture q = { .version = CIUKI_DISPLAY_CAPTURE_VERSION, .size = sizeof(q) };
    assert(!snapshot(&q));
    user_bytes = q.bytes; user_pixels = malloc(user_bytes); assert(user_pixels);
    q.address = USER_BASE; q.capacity = user_bytes; q.bytes = 0;
    busy_job = (struct display_batch *)&busy_capture_sleeps;   /* any non-null owner: never dereferenced here */
    batch_owner = busy_job; busy_capture_sleeps = 0; busy_capture_until = until;
    probe_sleep = busy_capture_sleep;
    uint64_t start = g_ticks;
    int e = snapshot(&q);
    probe_sleep = 0; batch_owner = 0;
    if (e != expect) { printf("FAIL busy capture until=%u: result %d expected %d\n", until, e, expect); exit(1); }
    if (!expect) {
        assert(busy_capture_sleeps == until && g_ticks - start == until);
        for (unsigned y = 0; y < 480; y += 97) for (unsigned x = 0; x < 640; x += 101) {
            uint32_t got; memcpy(&got, user_pixels + ((size_t)y * 640 + x) * 4, 4);
            assert(got == (pattern(x, y) & 0xffffff));
        }
    } else assert(g_ticks - start == CAPTURE_BUSY_MS);
    assert(!pins_live && blocks_free());
    free(user_pixels); user_pixels = 0; user_bytes = 0; contig_calls = contig_pages_max = 0;
}
int main(void)
{
    check_capture(1024, 768, 16, 2048);   /* the review's case: 64 KiB band, 128 KiB of output on 853cc0aec */
    check_capture(1000, 37, 16, 2048);    /* a band that is not a whole number of pages, pitch padding */
    check_capture(2048, 20, 16, 4096);    /* the widest panel: 8 rows a band */
    check_capture(1024, 768, 32, 4112);   /* the fixture's own 32 bpp boot mode */
    check_capture(640, 480, 32, 4112);
    check_capture(640,480,8,640);
    x555 = true; check_capture(640, 480, 16, 1280); x555 = false;
    check_capture(1000,37,8,1024);
    check_busy_capture(7, 0);                           /* a game's frame in flight: the capture waits 7 ms */
    check_busy_capture(CAPTURE_BUSY_MS + 100, -EAGAIN);  /* never free: bounded, still -EAGAIN */
    puts("fx-q3stab capture: a busy presenter (a full-screen game's frame) is waited for, bounded to CAPTURE_BUSY_MS PASS");
    puts("fx-ota ssh capture: banded XRGB8888 output at 8, 16 (565 and x1r5g5b5) and 32 bpp inside exact band and user buffers, reserved bits masked (X byte 0) PASS");
    return 0;
}
