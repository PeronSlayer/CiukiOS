/* fx-irqstall: device side of audioroute_irqchain_test.c. The production
 * native AC'97 provider (native.c) and the complete Linux v6.12 intel8x0 unit
 * over the ICH status/ack model (ich_irq_model.inc), a store-back codec and
 * fake PMM/pin/cache services. Registry claims, kmutexes and udelay are the
 * production ones linked from the chain side. Each port access is charged to
 * the chain side's model TSC, so the IRQ budget sees a member cost. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include "../../../src/kernel/drivers/audioroute/internal.h"
#undef snprintf
#undef strcmp
#undef kmalloc
#undef kfree
static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "irqchain device FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
#include "ich_irq_model.inc"
#include "audioroute_irqchain.h"

struct audio_state audio;
static struct audio_dma_device device;
static struct ichm ich;
static u16 codec[64];
static u8 config[256];
static u32 glob_cnt;
static uint64_t ticks;
static u8 memory[1024 * 1024] __attribute__((aligned(4096)));
static bool used[sizeof(memory) / 4096], pinned[sizeof(memory) / 4096];
static unsigned ticket;

void *crystal_host_p2v(u32 phys) { CHECK(phys < sizeof(memory)); return memory + phys; }
int ksnprintf(char *b, size_t n, const char *fmt, ...)
{ va_list a; va_start(a, fmt); int r = vsnprintf(b, n, fmt, a); va_end(a); return r; }
u32 pmm_alloc_dma_run(u32 pages, u32 align)
{
    CHECK(align == 1);
    for (unsigned i = 16; i + pages <= sizeof(used); i++) {
        unsigned j = 0;
        while (j < pages && !used[i + j]) j++;
        if (j != pages) continue;
        for (j = 0; j < pages; j++) used[i + j] = true;
        return i * 4096;
    }
    return 0;
}
void pmm_free(u32 phys) { CHECK(!(phys & 4095) && used[phys / 4096] && !pinned[phys / 4096]); used[phys / 4096] = false; }
int mm_pin(struct mm_pin *p)
{
    CHECK(!p->ticket);
    for (unsigned i = 0; i < p->pages; i++) { CHECK(used[p->first_pfn + i] && !pinned[p->first_pfn + i]); pinned[p->first_pfn + i] = true; }
    p->ticket = ++ticket;
    return 0;
}
bool mm_pin_valid(const struct mm_pin *p, u32 generation)
{
    if (!p->ticket || generation != p->generation) return false;
    for (unsigned i = 0; i < p->pages; i++) if (!pinned[p->first_pfn + i]) return false;
    return true;
}
int mm_unpin(struct mm_pin *p, u32 generation)
{
    CHECK(mm_pin_valid(p, generation));
    for (unsigned i = 0; i < p->pages; i++) pinned[p->first_pfn + i] = false;
    return 0;
}
int vmm_dma_uncached(u32 phys, u32 pages, bool value) { (void)phys; (void)pages; (void)value; return 0; }
u32 audio_pci_read(const struct ac97_io *io, const struct pci_func *p, unsigned off)
{ (void)io; CHECK(p->vendor == 0x8086 && !(off & 3) && off < 256); u32 v; memcpy(&v, config + off, 4); return v; }
void audio_pci_write(const struct ac97_io *io, const struct pci_func *p, unsigned off, u32 value, unsigned width)
{ (void)io; CHECK(p->vendor == 0x8086 && off + width <= 256); memcpy(config + off, &value, width); }
bool audio_pci_routed(const struct ac97_io *io, const struct pci_func *p) { (void)io; (void)p; return true; }
bool via82xx_match(const struct pci_func *p, enum audio_backend_kind *kind) { (void)p; (void)kind; return false; }
int ac97_platform_resources(struct audio_dma_device *d) { (void)d; return 0; }
int ac97_platform_admit(struct audio_dma_device *d) { CHECK(d == &device); return 0; }
u32 audio_hw_read(struct audio_dma_device *d, unsigned off, unsigned width) { return d->io.read(d->io.cookie, d->base + off, width); }
int audio_dma_codec_prepare(struct audio_dma_device *d, int (*read)(struct audio_dma_device *, u16, u16 *),
                            int (*write)(struct audio_dma_device *, u16, u16))
{
    (void)write; u16 hi, lo; int e = read(d, 0x7c, &hi);
    if (!e) e = read(d, 0x7e, &lo);
    if (!e) d->state.codec_id = (u32)hi << 16 | lo;
    return e;
}
int audio_dma_codec_mute(struct audio_dma_device *d, bool mute, int (*write)(struct audio_dma_device *, u16, u16))
{ return write(d, 2, mute ? 0x8000 : 0); }

/* NAMBAR 0x1000 (codec), NABMBAR 0x2000 (bus masters, GLOB_CNT/STA, CAS). */
static u32 io_read(void *cookie, u16 port, unsigned width)
{
    (void)cookie; irqchain_pio();
    if (port >= 0x1000 && port < 0x1100) { CHECK(width == 2); return codec[(port - 0x1000) / 2 % 64]; }
    CHECK(port >= 0x2000 && port + width <= 0x2100);
    unsigned o = port - 0x2000;
    if (ichm_owns(o)) return ichm_read(&ich, o, width);
    if (o == 0x2c) return glob_cnt;
    if (o == 0x30) return 0x100u | ichm_glob_int(&ich); /* primary codec ready */
    return 0;                                           /* CAS free, SDM absent */
}
static void io_write(void *cookie, u16 port, u32 v, unsigned width)
{
    (void)cookie; irqchain_pio();
    if (port >= 0x1000 && port < 0x1100) { CHECK(width == 2); codec[(port - 0x1000) / 2 % 64] = (u16)v; return; }
    CHECK(port >= 0x2000 && port + width <= 0x2100);
    unsigned o = port - 0x2000;
    if (ichm_owns(o)) { ichm_write(&ich, o, v, width); return; }
    if (o == 0x2c) glob_cnt = v & ~4u;                  /* warm reset self-clears */
    if (o == 0x30) ich.glob_writes++;                   /* RCS/S1R1/S0R1/GSCI only */
}
static uint64_t now(void *cookie) { (void)cookie; return ticks; }
static void sleep_ms(void *cookie, u32 n)
{
    (void)cookie;
    for (u32 i = 0; i < n; i++) { ticks++; ichm_consume(&ich, 1, 96); irqchain_thread_sleep(); }
}
static void claim_slot(unsigned slot, enum res_type type, u32 start, u32 bytes, bool share)
{
    int h = registry_claim(type, start, start + bytes, "ac97", share);
    CHECK(h >= 0);
    device.claims[slot] = h;
    device.generations[slot] = registry_get((unsigned)h)->generation;
    CHECK(!registry_activate(h, device.generations[slot]));
}
void irqchain_device_setup(void)
{
    ichm_reset(&ich, crystal_host_p2v);
    memset(codec, 0, sizeof(codec));
    codec[0x7c / 2] = 0x4144; codec[0x7e / 2] = 0x5361; codec[0x26 / 2] = 15; codec[0x28 / 2] = 4;
    memset(config, 0, sizeof(config));
    u32 v = 0x24158086u; memcpy(config, &v, 4); config[4] = 1;
    v = 0x1001; memcpy(config + 0x10, &v, 4); v = 0x2001; memcpy(config + 0x14, &v, 4);
    memset(&device, 0, sizeof(device));
    for (unsigned i = 0; i < 8; i++) device.claims[i] = -1;
    device.io = (struct ac97_io){ 0, io_read, io_write, now, sleep_ms };
    device.ops = &audioroute_native_ops; device.name = "ac97"; device.kind = AUDIO_ICH;
    device.state.irq = 11; device.base = 0x2000; device.bytes = 256; device.command = 1;
    device.audioroute_nam = 0x1000; device.audioroute_nam_bytes = 256;
    device.pci = (struct pci_func){ .vendor = 0x8086, .device = 0x2415, .dev = 31, .fn = 5, .class_code = 4, .subclass = 1,
        .command = 1, .irq_line = 11, .irq_pin = 2, .sub_vendor = 0x1af4, .sub_device = 0x1100, .bar = { 0x1001, 0x2001 } };
    claim_slot(0, RES_PORT, 0x2000, 256, false);
    claim_slot(1, RES_IRQ, 11, 1, true);
    claim_slot(7, RES_PORT, 0x1000, 256, false);
    device.dma_pages = AUDIO_HW_BYTES / 4096;
    device.phys = pmm_alloc_dma_run(device.dma_pages, 1);
    CHECK(device.phys);
    device.pcm = P2V(device.phys);
    claim_slot(4, RES_MMIO, device.phys, AUDIO_HW_BYTES, false);
    device.playback_pins[0] = (struct mm_pin){ .generation = device.generations[4], .first_pfn = device.phys / 4096, .pages = device.dma_pages };
    CHECK(!mm_pin(&device.playback_pins[0]));
    CHECK(!device.ops->prepare(&device));
    CHECK(device.audioroute && !audioroute_active);
}
/* The silent-DMA proof of backend_dma_init: START, a moving cursor, stop. */
void irqchain_device_prove(void)
{
    CHECK(!device.ops->start(&device, true));
    sleep_ms(0, 1);
    unsigned frame = 0;
    CHECK(!device.ops->cursor(&device, &frame) && frame);
    CHECK(!device.ops->halt(&device));
    CHECK(!ich.level && (ich.bm[1].sr & ICHM_DCH));
}
void irqchain_device_start(void) { CHECK(!device.ops->start(&device, false)); CHECK(ichm_running(&ich, 1)); }
int irqchain_device_halt(void) { return device.ops->halt(&device); }
void irqchain_device_complete(void) { ichm_consume(&ich, 1, 480); ichm_complete(&ich, 1); }
bool irqchain_device_level(void) { return ich.level; }
bool irqchain_device_running(void) { return ichm_running(&ich, 1); }
unsigned irqchain_device_lvi(void) { return ich.bm[1].lvi; }
unsigned irqchain_device_sr(void) { return ich.bm[1].sr; }
/* backend_irq for this owner: native ack() (GLOB_STA guard, then
 * snd_intel8x0_interrupt with IF clear), then the physical cursor read that
 * audio_dma_progress performs on a running transport. */
bool irqchain_device_ack(void)
{
    if (!device.ops->ack(&device)) return false;
    unsigned frame;
    if (ichm_running(&ich, 1)) (void)device.ops->cursor(&device, &frame);
    return true;
}
unsigned irqchain_device_checks(void) { return checks; }
void irqchain_device_release(void)
{
    CHECK(!device.ops->halt(&device));
    CHECK(!audioroute_native_release(&device));
    CHECK(!device.audioroute);
    CHECK(!mm_unpin(&device.playback_pins[0], device.playback_pins[0].generation));
    for (unsigned i = 0; i < device.dma_pages; i++) pmm_free(device.phys + i * 4096);
    for (unsigned i = 0; i < 8; i++) if (device.claims[i] >= 0) irqchain_release_claim(device.claims[i], device.generations[i]);
    for (unsigned i = 0; i < sizeof(used); i++) CHECK(!used[i] && !pinned[i]);
}
